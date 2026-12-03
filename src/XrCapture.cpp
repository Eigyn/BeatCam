#include "XrCapture.hpp"

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <dlfcn.h>
#include <unistd.h>

#include <jni.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <optional>
#include <utility>

#include "UnityEngine/SystemInfo.hpp"
#include "beatsaber-hook/shared/utils/hooking.hpp"
#include "logging.hpp"
#include "scotland2/shared/modloader.h"

// The few OpenXR 1.0 types and values used here, declared from the OpenXR specification
// (registry.khronos.org/OpenXR). The game's loader and runtime provide the functions.
namespace {
    using XrResult = int32_t;
    using XrStructureType = int32_t;
    using XrFlags64 = uint64_t;
    using XrInstance = struct XrInstance_T*;
    using XrSession = struct XrSession_T*;
    using XrSpace = struct XrSpace_T*;
    using XrSwapchain = struct XrSwapchain_T*;
    using XrVoidFunction = void (*)();

    constexpr XrStructureType kTypeExtensionProperties = 2, kTypeSystemGetInfo = 4, kTypeSystemProperties = 5,
                              kTypeSwapchainCreateInfo = 9, kTypeLayerProjection = 35,
                              kTypeLayerQuad = 36, kTypeReferenceSpaceCreateInfo = 37, kTypeImageAcquireInfo = 55,
                              kTypeImageWaitInfo = 56, kTypeImageReleaseInfo = 57, kTypeImageOpenGLES = 1000024002,
                              kTypeSecureContent = 1000072000;
    constexpr XrFlags64 kBlendSourceAlpha = 0x2, kUnpremultipliedAlpha = 0x4;
    constexpr XrFlags64 kUsageColorAttachment = 0x1, kUsageSampled = 0x20;
    constexpr XrFlags64 kSecureContentExclude = 0x1;
    constexpr int32_t kReferenceSpaceView = 1;
    constexpr int64_t kInfiniteDuration = 0x7fffffffffffffffLL;
    constexpr XrResult kTimeoutExpired = 1;  // XR_TIMEOUT_EXPIRED, a success code

    struct XrBase {
        XrStructureType type;
        void const* next;
    };
    struct XrQuaternionf {
        float x, y, z, w;
    };
    struct XrVector3f {
        float x, y, z;
    };
    struct XrPosef {
        XrQuaternionf orientation;
        XrVector3f position;
    };
    struct XrRect2Di {
        int32_t x, y, width, height;
    };
    struct XrSwapchainSubImage {
        XrSwapchain swapchain;
        XrRect2Di imageRect;
        uint32_t imageArrayIndex;
    };
    struct XrLayerHeader {
        XrStructureType type;
        void const* next;
        XrFlags64 layerFlags;
        XrSpace space;
    };
    struct XrLayerQuad {
        XrStructureType type;
        void const* next;
        XrFlags64 layerFlags;
        XrSpace space;
        int32_t eyeVisibility;
        XrSwapchainSubImage subImage;
        XrPosef pose;
        float width, height;
    };
    struct XrFrameEndInfo {
        XrStructureType type;
        void const* next;
        int64_t displayTime;
        int32_t environmentBlendMode;
        uint32_t layerCount;
        XrLayerHeader const* const* layers;
    };
    struct XrSecureContent {
        XrStructureType type;
        void const* next;
        XrFlags64 flags;
    };
    struct XrSwapchainCreateInfo {
        XrStructureType type;
        void const* next;
        XrFlags64 createFlags, usageFlags;
        int64_t format;
        uint32_t sampleCount, width, height, faceCount, arraySize, mipCount;
    };
    struct XrSwapchainImageGLES {
        XrStructureType type;
        void* next;
        uint32_t image;
    };
    struct XrImageWaitInfo {
        XrStructureType type;
        void const* next;
        int64_t timeout;
    };
    struct XrReferenceSpaceCreateInfo {
        XrStructureType type;
        void const* next;
        int32_t referenceSpaceType;
        XrPosef pose;
    };
    struct XrExtensionProperties {
        XrStructureType type;
        void* next;
        char extensionName[128];
        uint32_t extensionVersion;
    };
    struct XrSystemGetInfo {
        XrStructureType type;
        void const* next;
        int32_t formFactor;
    };
    struct XrSystemProperties {
        XrStructureType type;
        void* next;
        uint64_t systemId;
        uint32_t vendorId;
        char systemName[256];
        struct { uint32_t maxSwapchainImageHeight, maxSwapchainImageWidth, maxLayerCount; } graphicsProperties;
        struct { uint32_t orientationTracking, positionTracking; } trackingProperties;
    };

    struct {
        XrResult (*getProcAddr)(XrInstance, char const*, XrVoidFunction*);
        XrResult (*enumerateExtensions)(char const*, uint32_t, uint32_t*, XrExtensionProperties*);
        XrResult (*createSwapchain)(XrSession, XrSwapchainCreateInfo const*, XrSwapchain*);
        XrResult (*destroySwapchain)(XrSwapchain);
        XrResult (*enumerateImages)(XrSwapchain, uint32_t, uint32_t*, XrSwapchainImageGLES*);
        XrResult (*acquireImage)(XrSwapchain, XrBase const*, uint32_t*);
        XrResult (*waitImage)(XrSwapchain, XrImageWaitInfo const*);
        XrResult (*releaseImage)(XrSwapchain, XrBase const*);
        XrResult (*createReferenceSpace)(XrSession, XrReferenceSpaceCreateInfo const*, XrSpace*);
    } xr;
}

namespace BeatCam::XrCapture {
    namespace {
        // Measured in Quest 3 recordings (1920x1080). The recorder shows the left eye's view with
        // its picture facing straight ahead, cut off-center: as tangents (sideways or up distance
        // over distance ahead), 0.839 to each side and centered 0.105 below. So BeatCam's frame
        // faces straight ahead too, moved down; tilting it would make its top look narrower.
        // Set to portrait (1080x1920), the recorder's frame is this one turned on its side around the same center.
        // A Quest 3S's recorder and streams (BeamXR) show the same size centered straight ahead,
        // measured from a landscape and a portrait stream.
        // shortcut: Quest 3 and 3S only; other headsets use the Quest 3's numbers until measured.
        constexpr float kRecorderHalfWidth = 0.839f;
        constexpr float kRecorderHalfHeight = kRecorderHalfWidth * 9 / 16;  // the recorder's frame is 16:9
        std::atomic<float> recorderCenterY = -0.105f;  // set by headset in Show
        constexpr float kMargin = 1.02f;  // a little bigger, so the eye's offset leaves no black edge
        constexpr float kDistance = 5.0f;  // meters; far enough that the eye offset barely shifts it

        // A failed install is tried again at the next scene change (Hold or Stop), not every frame.
        std::atomic<bool> installRequested = false, installed = false, installFailed = false;

        // Long enough for a menu-to-song or song-to-menu load.
        constexpr auto kHoldLimit = std::chrono::seconds(8);
        // How long the game's frame waits for a capture image. One the runtime is slower to hand over
        // is waited for again on later frames, while capture keeps the last finished image.
        constexpr int64_t kCaptureWaitNs = 1'000'000;

        std::mutex mutex;
        struct {
            bool active = false, fresh = false, held = false;
            std::chrono::steady_clock::time_point heldSince{};
            std::vector<FrameLayer> layers;
            int width = 0, height = 0;
            bool portrait = false;
        } pending;  // guarded by mutex

        // The game's frame-submit thread only (Unity's render thread, like the queued calls). After a
        // failure the game's view shows until the next scene change tries again.
        struct {
            XrSession session = nullptr;  // the one view and swapchain belong to
            XrSpace view = nullptr;
            XrSwapchain swapchain = nullptr;
            std::vector<uint32_t> images;
            std::optional<uint32_t> acquired;  // a capture image acquired that the runtime hasn't made writable yet
            XrSwapchain blackSwapchain = nullptr;
            std::vector<uint32_t> blackImages;
            int width = 0, height = 0;
            bool portrait = false;
            bool hasImage = false, failed = false, logged = false;
            uint32_t maxLayerCount = 0;
            std::vector<FrameLayer> layers;
            std::vector<XrLayerHeader const*> submit;
            std::vector<XrSecureContent> secure;
            std::vector<std::pair<void const*, XrFlags64>> saved;
        } out;

        enum class Image { Drawn, Waiting, Failed };
        Image Draw(XrSwapchain swapchain, std::vector<uint32_t> const& images, int width, int height,
                   std::vector<FrameLayer> const& layers, std::optional<uint32_t>& acquired, int64_t timeout);

        bool CreateSwapchain(XrSession session, int width, int height, XrSwapchain& swapchain, std::vector<uint32_t>& textures) {
            XrSwapchainCreateInfo info{kTypeSwapchainCreateInfo, nullptr, 0, kUsageColorAttachment | kUsageSampled,
                                       GL_SRGB8_ALPHA8, 1, uint32_t(width), uint32_t(height), 1, 1, 1};
            if (auto r = xr.createSwapchain(session, &info, &swapchain); r < 0) {
                ERROR("Capture: could not create a {}x{} swapchain ({})", width, height, r);
                swapchain = nullptr;
                return false;
            }
            uint32_t count = 0;
            if (xr.enumerateImages(swapchain, 0, &count, nullptr) >= 0 && count > 0) {
                std::vector<XrSwapchainImageGLES> images(count, {kTypeImageOpenGLES, nullptr, 0});
                if (xr.enumerateImages(swapchain, count, &count, images.data()) >= 0 && count > 0) {
                    textures.clear();
                    for (uint32_t i = 0; i < count; ++i) textures.push_back(images[i].image);
                    INFO("Capture: {}x{} swapchain with {} images", width, height, count);
                    return true;
                }
            }
            ERROR("Capture: could not enumerate swapchain images");
            xr.destroySwapchain(swapchain);
            swapchain = nullptr;
            return false;
        }

        bool Prepare(XrSession session, int width, int height) {
            if (session != out.session) {
                // A new session (the old one ended) owns none of our objects; the old ones went with it.
                out.session = session;
                out.view = nullptr;
                out.swapchain = nullptr;
                out.acquired.reset();
                out.blackSwapchain = nullptr;
                out.hasImage = false;
            }
            if (!out.view) {
                XrReferenceSpaceCreateInfo info{kTypeReferenceSpaceCreateInfo, nullptr, kReferenceSpaceView, {{0, 0, 0, 1}, {0, 0, 0}}};
                if (auto r = xr.createReferenceSpace(session, &info, &out.view); r < 0) {
                    ERROR("Capture: could not create the head space ({})", r);
                    out.view = nullptr;
                    return false;
                }
            }
            if (!out.blackSwapchain) {
                if (!CreateSwapchain(session, 2, 2, out.blackSwapchain, out.blackImages)) return false;
                // Once per swapchain, whose first image the compositor has never had.
                std::optional<uint32_t> acquired;
                if (Draw(out.blackSwapchain, out.blackImages, 2, 2, {}, acquired, kInfiniteDuration) != Image::Drawn) {
                    xr.destroySwapchain(out.blackSwapchain);
                    out.blackSwapchain = nullptr;
                    return false;
                }
                INFO("Capture: headset-only black backing ready");
            }
            if (out.swapchain && (out.width != width || out.height != height)) {
                xr.destroySwapchain(out.swapchain);
                out.swapchain = nullptr;
                out.acquired.reset();
                out.hasImage = false;
            }
            if (!out.swapchain) {
                if (!CreateSwapchain(session, width, height, out.swapchain, out.images)) return false;
                out.width = width;
                out.height = height;
            }
            return true;
        }

        // Draws the layers into the swapchain's next image and hands it to the compositor. Waiting: the
        // runtime didn't make the image writable within timeout. It stays acquired in `acquired`, the
        // next call waits for it again, and the compositor keeps the last image released.
        Image Draw(XrSwapchain swapchain, std::vector<uint32_t> const& images, int width, int height,
                   std::vector<FrameLayer> const& layers, std::optional<uint32_t>& acquired, int64_t timeout) {
            if (!acquired) {
                uint32_t index = 0;
                XrBase const acquire{kTypeImageAcquireInfo, nullptr};
                if (auto r = xr.acquireImage(swapchain, &acquire, &index); r < 0) {
                    ERROR("Capture: could not acquire a swapchain image ({})", r);
                    return Image::Failed;
                }
                acquired = index;
            }
            XrImageWaitInfo const wait{kTypeImageWaitInfo, nullptr, timeout};
            if (auto r = xr.waitImage(swapchain, &wait); r == kTimeoutExpired) {
                return Image::Waiting;
            } else if (r < 0) {
                ERROR("Capture: could not wait for a swapchain image ({})", r);
                return Image::Failed;
            }
            uint32_t const index = *std::exchange(acquired, std::nullopt);
            bool const ok = index < images.size() && RenderBridge::DrawLayers(images[index], width, height, layers);
            XrBase const release{kTypeImageReleaseInfo, nullptr};
            xr.releaseImage(swapchain, &release);
            if (!ok) ERROR("Capture: could not draw the frame into the swapchain");
            return ok ? Image::Drawn : Image::Failed;
        }

        void LogFirstFrame(XrFrameEndInfo const* info) {
            out.logged = true;
            std::string layers;
            for (uint32_t i = 0; i < info->layerCount; ++i)
                layers += fmt::format(" [type {} flags 0x{:x}]", info->layers[i]->type, info->layers[i]->layerFlags);
            INFO("Capture: first frame on thread {}, EGL context {}, blend mode {}, {} game layers:{}", gettid(),
                 fmt::ptr(eglGetCurrentContext()), info->environmentBlendMode, info->layerCount, layers);
        }
    }

    MAKE_HOOK_NO_CATCH(EndFrame, nullptr, XrResult, XrSession session, XrFrameEndInfo const* info) {
        if (info->layerCount == 0 || out.maxLayerCount < 2 || info->layerCount > out.maxLayerCount - 2)
            return EndFrame(session, info);
        auto const bottom = info->layers[0];
        // Loading quads leave our head-locked image uncovered; only a game projection can hide it.
        if (bottom->type != kTypeLayerProjection ||
            ((bottom->layerFlags & kBlendSourceAlpha) && (bottom->layerFlags & kUnpremultipliedAlpha)))
            return EndFrame(session, info);
        bool active, fresh, held;
        {
            std::lock_guard lock(mutex);
            if (pending.held && std::chrono::steady_clock::now() - pending.heldSince > kHoldLimit) {
                INFO("Capture: no BeatCam cameras took over; showing the game again");
                pending.active = pending.held = false;
            }
            active = pending.active && !out.failed;
            fresh = active && pending.fresh;
            held = pending.held;
            if (fresh) {
                out.layers = pending.layers;
                pending.fresh = false;
            }
        }
        if (!active) return EndFrame(session, info);
        if (!out.logged) LogFirstFrame(info);
        // A new frame, or the last one if its image wasn't ready then (not while held: its cameras'
        // textures may be gone).
        if (fresh || (out.acquired && !held && session == out.session)) {
            if (fresh) {
                int width, height;
                {
                    std::lock_guard lock(mutex);
                    width = pending.width;
                    height = pending.height;
                    out.portrait = pending.portrait;
                }
                if (!Prepare(session, width, height)) {
                    out.failed = true;
                    return EndFrame(session, info);
                }
            }
            // The game's frame never waits long for capture: meanwhile the quad shows the last finished
            // image, or before there is one, the game's own layers go out.
            auto const image = Draw(out.swapchain, out.images, out.width, out.height, out.layers, out.acquired, kCaptureWaitNs);
            if (image == Image::Failed) {
                out.failed = true;
                return EndFrame(session, info);
            }
            if (image == Image::Drawn) out.hasImage = true;
        }
        // Nothing to add: no image yet, a frame without game layers (BeatCam's would show in the
        // headset itself), or a held image from a session that has since ended.
        if (!out.hasImage || info->layerCount == 0 || session != out.session) return EndFrame(session, info);

        // Cover the recorder's whole frame: an output wider than it loses its sides, a narrower one
        // its top and bottom, but the game's excluded view never shows around it.
        float const halfWidth = out.portrait ? kRecorderHalfHeight : kRecorderHalfWidth;
        float const halfHeight = out.portrait ? kRecorderHalfWidth : kRecorderHalfHeight;
        float const scale = std::max(halfWidth, halfHeight * out.width / out.height) * 2 * kDistance * kMargin;
        XrLayerQuad quad{kTypeLayerQuad, nullptr, 0, out.view, 0, {out.swapchain, {0, 0, out.width, out.height}, 0},
                         {{0, 0, 0, 1}, {0, kDistance * recorderCenterY.load(), -kDistance}}, scale, scale * out.height / out.width};
        // The head-locked backing hides capture even when a stalled game projection is reprojected away.
        XrSecureContent blackSecure{kTypeSecureContent, nullptr, kSecureContentExclude};
        XrLayerQuad backing = quad;
        backing.next = &blackSecure;
        backing.subImage = {out.blackSwapchain, {0, 0, 2, 2}, 0};
        backing.width *= 1.05f;
        backing.height *= 1.05f;
        // Back to front: capture, headset-only black, then the game's headset-only layers.
        out.submit.assign(1, reinterpret_cast<XrLayerHeader const*>(&quad));
        out.submit.push_back(reinterpret_cast<XrLayerHeader const*>(&backing));
        out.secure.resize(info->layerCount);
        out.saved.resize(info->layerCount);
        for (uint32_t i = 0; i < info->layerCount; ++i) {
            auto layer = const_cast<XrLayerHeader*>(info->layers[i]);
            if (std::find(info->layers, info->layers + i, layer) != info->layers + i) {
                out.submit.push_back(layer);
                continue;
            }
            out.saved[i] = {layer->next, layer->layerFlags};
            out.secure[i] = {kTypeSecureContent, layer->next, kSecureContentExclude};
            layer->next = &out.secure[i];
            // The headset must not see BeatCam through the game's bottom layer. With premultiplied
            // alpha, blending over nothing (black) looks the same as not blending.
            if (i == 0 && layer->type == kTypeLayerProjection && (layer->layerFlags & kBlendSourceAlpha) &&
                !(layer->layerFlags & kUnpremultipliedAlpha))
                layer->layerFlags &= ~kBlendSourceAlpha;
            out.submit.push_back(layer);
        }
        XrFrameEndInfo frame = *info;
        frame.layerCount = uint32_t(out.submit.size());
        frame.layers = out.submit.data();
        XrResult const result = EndFrame(session, &frame);
        // The game owns these layers; give them back as they were.
        for (uint32_t i = 0; i < info->layerCount; ++i) {
            auto layer = const_cast<XrLayerHeader*>(info->layers[i]);
            if (std::find(info->layers, info->layers + i, layer) != info->layers + i) continue;
            layer->next = out.saved[i].first;
            layer->layerFlags = out.saved[i].second;
        }
        if (result < 0) {
            ERROR("Capture: the runtime refused the frame with BeatCam's layer ({}); capture shows the game again", result);
            out.failed = true;
        }
        return result;
    }

    namespace {
        void* OpenLoaded(char const* name) {
            if (auto handle = dlopen(name, RTLD_NOW | RTLD_NOLOAD)) return handle;
            auto const path = modloader::get_libil2cpp_path().parent_path() / name;
            return dlopen(path.c_str(), RTLD_NOW | RTLD_NOLOAD);
        }

        // Render thread, so the hook is never written while the game is inside xrEndFrame.
        bool TryInstall() {
            void* ovr = OpenLoaded("libOVRPlugin.so");
            void* loader = OpenLoaded("libopenxr_loader.so");
            if (!ovr || !loader) {
                ERROR("Capture: OVRPlugin or the OpenXR loader is not loaded ({})", dlerror());
                return false;
            }
            auto handles = reinterpret_cast<int (*)(uint64_t*, uint64_t*)>(dlsym(ovr, "ovrp_GetNativeOpenXRHandles"));
            xr.getProcAddr = reinterpret_cast<decltype(xr.getProcAddr)>(dlsym(loader, "xrGetInstanceProcAddr"));
            uint64_t instanceHandle = 0, sessionHandle = 0;
            if (!handles || !xr.getProcAddr || handles(&instanceHandle, &sessionHandle) != 0 || !instanceHandle) {
                ERROR("Capture: could not get the game's OpenXR instance");
                return false;
            }
            auto const instance = reinterpret_cast<XrInstance>(instanceHandle);
            auto get = [&]<typename T>(T& fn, XrInstance from, char const* name) {
                XrVoidFunction f = nullptr;
                xr.getProcAddr(from, name, &f);
                fn = reinterpret_cast<T>(f);
                if (!f) ERROR("Capture: no {}", name);
                return f != nullptr;
            };
            XrResult (*endFrame)(XrSession, XrFrameEndInfo const*) = nullptr;
            XrResult (*getSystem)(XrInstance, XrSystemGetInfo const*, uint64_t*) = nullptr;
            XrResult (*getSystemProperties)(XrInstance, uint64_t, XrSystemProperties*) = nullptr;
            if (!get(xr.enumerateExtensions, nullptr, "xrEnumerateInstanceExtensionProperties") ||
                !get(getSystem, instance, "xrGetSystem") || !get(getSystemProperties, instance, "xrGetSystemProperties") ||
                !get(endFrame, instance, "xrEndFrame") || !get(xr.createSwapchain, instance, "xrCreateSwapchain") ||
                !get(xr.destroySwapchain, instance, "xrDestroySwapchain") ||
                !get(xr.enumerateImages, instance, "xrEnumerateSwapchainImages") ||
                !get(xr.acquireImage, instance, "xrAcquireSwapchainImage") || !get(xr.waitImage, instance, "xrWaitSwapchainImage") ||
                !get(xr.releaseImage, instance, "xrReleaseSwapchainImage") ||
                !get(xr.createReferenceSpace, instance, "xrCreateReferenceSpace"))
                return false;

            uint64_t system = 0;
            XrSystemGetInfo const systemInfo{kTypeSystemGetInfo, nullptr, 1};  // head-mounted display
            XrSystemProperties properties{kTypeSystemProperties, nullptr};
            if (getSystem(instance, &systemInfo, &system) < 0 || getSystemProperties(instance, system, &properties) < 0 ||
                properties.graphicsProperties.maxLayerCount == 0) {
                ERROR("Capture: could not query the runtime's layer limit");
                return false;
            }
            out.maxLayerCount = properties.graphicsProperties.maxLayerCount;
            INFO("Capture: runtime permits {} composition layers", out.maxLayerCount);

            uint32_t count = 0;
            xr.enumerateExtensions(nullptr, 0, &count, nullptr);
            std::vector<XrExtensionProperties> extensions(count, {kTypeExtensionProperties, nullptr, {}, 0});
            xr.enumerateExtensions(nullptr, count, &count, extensions.data());
            bool const supported = std::any_of(extensions.begin(), extensions.end(), [](auto const& e) {
                return std::strcmp(e.extensionName, "XR_FB_composition_layer_secure_content") == 0;
            });
            INFO("Capture: runtime {} XR_FB_composition_layer_secure_content; hooking xrEndFrame at {}",
                 supported ? "supports" : "does not support", fmt::ptr(reinterpret_cast<void*>(endFrame)));

            static auto logger = Paper::ConstLoggerContext(MOD_ID);
            INSTALL_HOOK_DIRECT(logger, EndFrame, reinterpret_cast<void*>(endFrame));
            installed = true;
            return true;
        }

        // Main thread, at a scene change: a failed install or frame gets one more try.
        void AllowRetry() {
            if (installFailed.exchange(false)) installRequested = false;
            RenderBridge::QueueCall([] {
                std::lock_guard lock(mutex);
                out.failed = false;
            });
        }
    }

    namespace {
        // Meta's runtime treats hidden-from-capture layers as protected video, and stops the
        // recorder and casting from capturing the game's audio. The sound is the player's own
        // game, so set the app's policy back to AudioManager.ALLOW_CAPTURE_BY_ALL. Main thread.
        void AllowAudioCapture() {
            constexpr jint kAllowCaptureByAll = 1;
            static jobject audio = nullptr;
            static jmethodID getPolicy = nullptr, setPolicy = nullptr;
            static bool failed = false;
            JNIEnv* env = nullptr;
            if (failed || !modloader_jvm || modloader_jvm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) return;
            auto check = [&](char const* step) {
                if (!env->ExceptionCheck()) return true;
                env->ExceptionClear();
                ERROR("Capture: could not keep game audio capturable ({})", step);
                failed = true;
                return false;
            };
            if (!audio) {
                jclass thread = env->FindClass("android/app/ActivityThread");
                if (!check("ActivityThread") || !thread) return;
                jobject app = env->CallStaticObjectMethod(thread, env->GetStaticMethodID(thread, "currentApplication", "()Landroid/app/Application;"));
                if (!check("currentApplication") || !app) return;
                jstring name = env->NewStringUTF("audio");
                jobject manager = env->CallObjectMethod(app, env->GetMethodID(env->GetObjectClass(app), "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;"), name);
                if (!check("getSystemService") || !manager) return;
                jclass managerClass = env->GetObjectClass(manager);
                getPolicy = env->GetMethodID(managerClass, "getAllowedCapturePolicy", "()I");
                setPolicy = env->GetMethodID(managerClass, "setAllowedCapturePolicy", "(I)V");
                if (!check("capture policy methods")) return;
                audio = env->NewGlobalRef(manager);
            }
            jint const policy = env->CallIntMethod(audio, getPolicy);
            if (!check("getAllowedCapturePolicy") || policy == kAllowCaptureByAll) return;
            env->CallVoidMethod(audio, setPolicy, kAllowCaptureByAll);
            if (check("setAllowedCapturePolicy")) INFO("Capture: game audio was blocked from capture (policy {}); allowed it again", policy);
        }
    }

    void Show(std::vector<FrameLayer> layers, int width, int height, bool portrait) {
        if (!installRequested.exchange(true)) {
            // Unity's deviceModel, on the main thread, e.g. "Oculus Quest 3S".
            auto const model = static_cast<std::string>(UnityEngine::SystemInfo::get_deviceModel());
            if (model.find("Quest 3S") != std::string::npos) recorderCenterY = 0;
            INFO("Capture: placing BeatCam's frame for {} ({:.3f} below straight ahead)", model, -recorderCenterY.load());
            RenderBridge::QueueCall([] { installFailed = !TryInstall(); });
        }
        // The runtime blocks it on the first frame it sees with our layers, a frame or two after this.
        static auto lastAudioCheck = std::chrono::steady_clock::time_point{};
        if (auto now = std::chrono::steady_clock::now(); installed && now - lastAudioCheck > std::chrono::milliseconds(250)) {
            lastAudioCheck = now;
            AllowAudioCapture();
        }
        RenderBridge::QueueCall([layers = std::move(layers), width, height, portrait] {
            if (!installed) return;
            std::lock_guard lock(mutex);
            pending.active = pending.fresh = true;
            pending.held = false;
            pending.layers = layers;
            pending.width = width;
            pending.height = height;
            pending.portrait = portrait;
        });
    }

    void Hold() {
        if (!installRequested) return;
        AllowRetry();
        RenderBridge::QueueCall([] {
            std::lock_guard lock(mutex);
            if (!pending.active || pending.held) return;
            // The last frame stays in the swapchain; nothing may read the cameras' textures now.
            pending.fresh = false;
            pending.held = true;
            pending.heldSince = std::chrono::steady_clock::now();
        });
    }

    float RefreshRate() {
        // OVRPlugin's query behind OVRDisplay.displayFrequency; 0 is ovrpSuccess.
        static auto const get = [] {
            void* ovr = OpenLoaded("libOVRPlugin.so");
            return ovr ? reinterpret_cast<int (*)(float*)>(dlsym(ovr, "ovrp_GetSystemDisplayFrequency2")) : nullptr;
        }();
        float hz = 0;
        if (!get || get(&hz) != 0) hz = 0;
        static float logged = -1;
        if (hz != logged) {
            logged = hz;
            INFO("Headset refresh rate: {:.0f} Hz{}", hz, get ? "" : " (OVRPlugin has no query)");
        }
        return hz;
    }

    void Stop() {
        if (!installRequested) return;
        AllowRetry();
        RenderBridge::QueueCall([] {
            std::lock_guard lock(mutex);
            pending.active = pending.fresh = pending.held = false;
        });
    }
}
