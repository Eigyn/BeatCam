#include "RenderBridge.hpp"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl31.h>

#include <deque>
#include <functional>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "Recording.hpp"
#include "UnityEngine/GL.hpp"
#include "System/IntPtr.hpp"
#include "logging.hpp"

namespace BeatCam::RenderBridge {
    namespace {
        struct Command {
            enum class Kind { Frame, End, Call } kind;
            std::shared_ptr<Recording> recording;
            std::vector<FrameLayer> layers;
            int64_t ptsNs = 0;
            std::function<void()> call;
        };

        std::mutex queueMutex;
        std::deque<Command> queue;  // guarded by queueMutex

        // Render thread only.
        struct {
            EGLContext triedContext = reinterpret_cast<EGLContext>(-1);  // the Unity context Init last ran with
            bool ready = false;
            EGLDisplay display = EGL_NO_DISPLAY;
            EGLConfig config = nullptr;
            EGLContext context = EGL_NO_CONTEXT;
            EGLContext unityContext = EGL_NO_CONTEXT;  // the one ours shares objects with
            GLuint program = 0;
            GLuint targetFbo = 0;  // ours, for DrawLayers
            PFNEGLPRESENTATIONTIMEANDROIDPROC presentationTime = nullptr;
            std::unordered_map<Recording*, EGLSurface> surfaces;
        } gl;

        char const* const kVertex = R"(#version 300 es
out vec2 uv;
void main() {
    // One triangle that covers the viewport.
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
})";
        char const* const kFragment = R"(#version 300 es
precision highp float;
in vec2 uv;
uniform sampler2D tex;
uniform int convert;  // 0 none, 1 linear to sRGB-encoded, 2 sRGB-encoded to linear
out vec4 color;
// Sampling an sRGB texture returns linear values; video expects them sRGB-encoded. An sRGB
// target encodes on write, so it needs linear values.
vec3 toSrgb(vec3 c) { return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c)); }
vec3 toLinear(vec3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c)); }
void main() {
    vec3 c = texture(tex, uv).rgb;
    color = vec4(convert == 1 ? toSrgb(c) : convert == 2 ? toLinear(c) : c, 1.0);
})";

        GLuint Compile(GLenum type, char const* src) {
            GLuint s = glCreateShader(type);
            glShaderSource(s, 1, &src, nullptr);
            glCompileShader(s);
            GLint ok = 0;
            glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
            if (!ok) {
                char log[512] = {};
                glGetShaderInfoLog(s, sizeof(log), nullptr, log);
                ERROR("S2: shader compile failed: {}", log);
            }
            return s;
        }

        bool BuildProgram() {
            GLuint vs = Compile(GL_VERTEX_SHADER, kVertex), fs = Compile(GL_FRAGMENT_SHADER, kFragment);
            gl.program = glCreateProgram();
            glAttachShader(gl.program, vs);
            glAttachShader(gl.program, fs);
            glLinkProgram(gl.program);
            glDeleteShader(vs);
            glDeleteShader(fs);
            GLint ok = 0;
            glGetProgramiv(gl.program, GL_LINK_STATUS, &ok);
            if (!ok) {
                ERROR("S2: program link failed");
                // A kept handle would pass for a working program on the next draw.
                glDeleteProgram(gl.program);
                gl.program = 0;
            }
            return ok;
        }

        // Creates our own context in Unity's share group, so Unity's GL state is never touched.
        bool Init() {
            EGLContext unity = eglGetCurrentContext();
            if (unity == EGL_NO_CONTEXT) {
                ERROR("S2 FAIL: no current EGL context on Unity's render thread (is the game on Vulkan?)");
                return false;
            }
            gl.display = eglGetCurrentDisplay();
            INFO("S2: render thread GL: {} | {}", (char const*)glGetString(GL_RENDERER), (char const*)glGetString(GL_VERSION));

            EGLint const attribs[] = {EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
                                      EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR, EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                                      EGL_RECORDABLE_ANDROID, 1, EGL_NONE};
            EGLint count = 0;
            if (!eglChooseConfig(gl.display, attribs, &gl.config, 1, &count) || count < 1) {
                ERROR("S2 FAIL: no recordable EGL config (0x{:x})", eglGetError());
                return false;
            }
            EGLint const ctxAttribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
            gl.context = eglCreateContext(gl.display, gl.config, unity, ctxAttribs);
            if (gl.context == EGL_NO_CONTEXT) {
                ERROR("S2 FAIL: eglCreateContext shared with Unity failed (0x{:x})", eglGetError());
                return false;
            }
            gl.unityContext = unity;
            gl.presentationTime = (PFNEGLPRESENTATIONTIMEANDROIDPROC)eglGetProcAddress("eglPresentationTimeANDROID");
            INFO("S2: shared EGL context ready");
            return true;
        }

        // Draws the layers into the bound framebuffer; our context must be current.
        void Composite(std::vector<FrameLayer> const& layers, int width, int height, bool srgbTarget) {
            glViewport(0, 0, width, height);
            glDisable(GL_BLEND);
            glDisable(GL_DEPTH_TEST);
            glDisable(GL_CULL_FACE);
            glDisable(GL_SCISSOR_TEST);
            glClearColor(0, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            glUseProgram(gl.program);
            glActiveTexture(GL_TEXTURE0);
            glUniform1i(glGetUniformLocation(gl.program, "tex"), 0);
            GLint const convertLocation = glGetUniformLocation(gl.program, "convert");
            // Each camera has its own texture; place them like Camera2's screen layout. A
            // viewport may reach past the frame, which crops that camera as Camera2 does.
            for (auto const& layer : layers) {
                glBindTexture(GL_TEXTURE_2D, layer.texture);
                glUniform1i(convertLocation, srgbTarget ? (layer.linear ? 0 : 2) : (layer.linear ? 1 : 0));
                glViewport(layer.x, layer.y, layer.width, layer.height);
                glDrawArrays(GL_TRIANGLES, 0, 3);
            }
            glBindTexture(GL_TEXTURE_2D, 0);
        }

        void DrawFrame(Command const& c) {
            Recording* r = c.recording.get();
            auto it = gl.surfaces.find(r);
            if (it == gl.surfaces.end()) {
                EGLint const none[] = {EGL_NONE};
                EGLSurface s = eglCreateWindowSurface(gl.display, gl.config, r->InputWindow(), none);
                if (s == EGL_NO_SURFACE) ERROR("S2 FAIL: encoder window surface (0x{:x})", eglGetError());
                it = gl.surfaces.emplace(r, s).first;
            }
            EGLSurface surface = it->second;
            if (surface == EGL_NO_SURFACE) {
                r->Stop(true);
                return;
            }

            EGLContext prevContext = eglGetCurrentContext();
            EGLSurface prevDraw = eglGetCurrentSurface(EGL_DRAW), prevRead = eglGetCurrentSurface(EGL_READ);
            // Unity's camera render was queued in its own context; wait for it on the GPU.
            GLsync fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);

            if (!eglMakeCurrent(gl.display, surface, surface, gl.context)) {
                ERROR("S2: eglMakeCurrent failed (0x{:x})", eglGetError());
                glDeleteSync(fence);
                r->Stop(true);
                return;
            }
            glWaitSync(fence, 0, GL_TIMEOUT_IGNORED);
            glDeleteSync(fence);

            if (gl.program || BuildProgram()) {
                Composite(c.layers, r->Width(), r->Height(), false);
                if (gl.presentationTime) gl.presentationTime(gl.display, surface, c.ptsNs);
                if (!eglSwapBuffers(gl.display, surface)) {
                    ERROR("Could not submit the recording frame (0x{:x})", eglGetError());
                    r->Stop(true);
                }
            } else {
                r->Stop(true);
            }
            eglMakeCurrent(gl.display, prevDraw, prevRead, prevContext);
        }

        void EndRecording(Command const& c) {
            auto it = gl.surfaces.find(c.recording.get());
            if (it != gl.surfaces.end()) {
                if (it->second != EGL_NO_SURFACE) eglDestroySurface(gl.display, it->second);
                gl.surfaces.erase(it);
            }
            c.recording->EndVideoInput();
        }

        void OnRenderEvent(int) {
            Command c;
            {
                std::lock_guard lock(queueMutex);
                if (queue.empty()) return;
                c = std::move(queue.front());
                queue.pop_front();
            }
            EGLContext const current = eglGetCurrentContext();
            if (gl.ready && current != gl.unityContext) {
                // Unity can recreate its context across an app pause; ours must share with the new one.
                WARNING("Unity's GL context changed; recreating the encoder context");
                eglDestroyContext(gl.display, gl.context);
                gl.context = EGL_NO_CONTEXT;
                gl.program = 0;
                gl.targetFbo = 0;
                gl.ready = false;
            }
            // Setup is tried once per Unity context, so a failure is retried when the context changes.
            if (!gl.ready && current != gl.triedContext) {
                gl.triedContext = current;
                gl.ready = Init();
            }
            if (c.kind == Command::Kind::Call) {
                c.call();
            } else if (c.kind == Command::Kind::End) {
                EndRecording(c);
            } else if (gl.ready) {
                DrawFrame(c);
            } else {
                c.recording->Stop(true);
            }
        }

        void Issue(Command c) {
            {
                std::lock_guard lock(queueMutex);
                queue.push_back(std::move(c));
            }
            UnityEngine::GL::IssuePluginEvent(System::IntPtr(reinterpret_cast<void*>(&OnRenderEvent)), 0);
        }
    }

    void QueueFrame(std::shared_ptr<Recording> const& recording, std::vector<FrameLayer> layers, int64_t ptsNs) {
        Issue({Command::Kind::Frame, recording, std::move(layers), ptsNs});
    }

    void QueueEnd(std::shared_ptr<Recording> const& recording) { Issue({Command::Kind::End, recording}); }

    void QueueCall(std::function<void()> call) { Issue({.kind = Command::Kind::Call, .call = std::move(call)}); }

    bool DrawLayers(uint32_t target, int width, int height, std::vector<FrameLayer> const& layers) {
        if (!gl.ready) return false;
        EGLContext const prevContext = eglGetCurrentContext();
        EGLSurface const prevDraw = eglGetCurrentSurface(EGL_DRAW), prevRead = eglGetCurrentSurface(EGL_READ);
        // The cameras rendered in the caller's context; wait for them on the GPU.
        GLsync before = prevContext != EGL_NO_CONTEXT ? glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0) : nullptr;
        if (!eglMakeCurrent(gl.display, EGL_NO_SURFACE, EGL_NO_SURFACE, gl.context)) {
            ERROR("Could not switch to the capture context (0x{:x})", eglGetError());
            if (before) glDeleteSync(before);
            return false;
        }
        if (before) {
            glWaitSync(before, 0, GL_TIMEOUT_IGNORED);
            glDeleteSync(before);
        }
        if (!gl.targetFbo) glGenFramebuffers(1, &gl.targetFbo);
        glBindFramebuffer(GL_FRAMEBUFFER, gl.targetFbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target, 0);
        GLint format = 0;
        glBindTexture(GL_TEXTURE_2D, target);
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &format);
        bool const ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE && (gl.program || BuildProgram());
        if (ok) Composite(layers, width, height, format == GL_SRGB8_ALPHA8);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        // The caller hands the target on in its own context, so that context waits for our draw.
        GLsync after = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        glFlush();
        eglMakeCurrent(gl.display, prevDraw, prevRead, prevContext);
        if (prevContext != EGL_NO_CONTEXT) glWaitSync(after, 0, GL_TIMEOUT_IGNORED);
        glDeleteSync(after);
        return ok;
    }
}
