#include "Microphone.hpp"

#include <aaudio/AAudio.h>
#include <dlfcn.h>
#include <jni.h>

#include <cstring>

#include "logging.hpp"
#include "scotland2/shared/modloader.h"

namespace BeatCam::Microphone {
    namespace {
        constexpr char const* kPermission = "android.permission.RECORD_AUDIO";

        // Main thread's JNI env, with a local frame the caller pops.
        JNIEnv* Env() {
            JNIEnv* env = nullptr;
            if (!modloader_jvm || modloader_jvm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) return nullptr;
            return env->PushLocalFrame(32) == JNI_OK ? env : nullptr;
        }

        jobject Application(JNIEnv* env) {
            jclass thread = env->FindClass("android/app/ActivityThread");
            if (!thread) return nullptr;
            return env->CallStaticObjectMethod(thread, env->GetStaticMethodID(thread, "currentApplication", "()Landroid/app/Application;"));
        }

        bool Declared(JNIEnv* env, jobject app) {
            jclass context = env->GetObjectClass(app);
            jobject manager = env->CallObjectMethod(app, env->GetMethodID(context, "getPackageManager", "()Landroid/content/pm/PackageManager;"));
            jobject name = env->CallObjectMethod(app, env->GetMethodID(context, "getPackageName", "()Ljava/lang/String;"));
            if (env->ExceptionCheck() || !manager || !name) return false;
            constexpr jint kGetPermissions = 4096;  // PackageManager.GET_PERMISSIONS
            jobject info = env->CallObjectMethod(manager, env->GetMethodID(env->GetObjectClass(manager), "getPackageInfo",
                                                 "(Ljava/lang/String;I)Landroid/content/pm/PackageInfo;"), name, kGetPermissions);
            if (env->ExceptionCheck() || !info) return false;
            auto permissions = static_cast<jobjectArray>(
                env->GetObjectField(info, env->GetFieldID(env->GetObjectClass(info), "requestedPermissions", "[Ljava/lang/String;")));
            if (env->ExceptionCheck() || !permissions) return false;
            for (jsize i = 0, n = env->GetArrayLength(permissions); i < n; ++i) {
                auto permission = static_cast<jstring>(env->GetObjectArrayElement(permissions, i));
                char const* text = env->GetStringUTFChars(permission, nullptr);
                bool const match = text && std::strcmp(text, kPermission) == 0;
                if (text) env->ReleaseStringUTFChars(permission, text);
                if (match) return true;
            }
            return false;
        }

        aaudio_data_callback_result_t OnData(AAudioStream*, void* user, void* data, int32_t frames) {
            static_cast<std::function<void(float const*, int)>*>(user)->operator()(static_cast<float const*>(data), frames);
            return AAUDIO_CALLBACK_RESULT_CONTINUE;
        }
    }

    Access GetAccess() {
        JNIEnv* env = Env();
        if (!env) return Access::NotAllowed;
        Access access = Access::NotAllowed;
        if (jobject app = Application(env); app && !env->ExceptionCheck()) {
            if (!Declared(env, app)) {
                access = Access::NotPatched;
            } else {
                jint const granted = env->CallIntMethod(app, env->GetMethodID(env->GetObjectClass(app), "checkSelfPermission",
                                                                              "(Ljava/lang/String;)I"), env->NewStringUTF(kPermission));
                if (!env->ExceptionCheck() && granted == 0) access = Access::Allowed;  // PERMISSION_GRANTED
            }
        }
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->PopLocalFrame(nullptr);
        return access;
    }

    void RequestAccess() {
        JNIEnv* env = Env();
        if (!env) return;
        // Unity's activity; the main thread runs under Unity's class loader, so FindClass sees it.
        jclass player = env->FindClass("com/unity3d/player/UnityPlayer");
        jobject activity = player ? env->GetStaticObjectField(player, env->GetStaticFieldID(player, "currentActivity", "Landroid/app/Activity;")) : nullptr;
        if (activity && !env->ExceptionCheck()) {
            jobjectArray permissions = env->NewObjectArray(1, env->FindClass("java/lang/String"), env->NewStringUTF(kPermission));
            env->CallVoidMethod(activity, env->GetMethodID(env->GetObjectClass(activity), "requestPermissions", "([Ljava/lang/String;I)V"),
                                permissions, jint(1));
        }
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            WARNING("Could not ask for microphone access; allow it in the Quest's app permissions");
        }
        env->PopLocalFrame(nullptr);
    }

    std::unique_ptr<Capture> Capture::Open(int sampleRate, std::function<void(float const*, int)> onSamples) {
        std::unique_ptr<Capture> capture(new Capture());
        capture->onSamples = std::move(onSamples);
        AAudioStreamBuilder* builder = nullptr;
        if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK) return nullptr;
        AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_INPUT);
        AAudioStreamBuilder_setSampleRate(builder, sampleRate);
        AAudioStreamBuilder_setChannelCount(builder, 1);
        AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_FLOAT);
        // Voice-call processing removes the game sound the headset speakers put into the mic.
        AAudioStreamBuilder_setInputPreset(builder, AAUDIO_INPUT_PRESET_VOICE_COMMUNICATION);
        // That preset is private by default, which would silence the Quest recorder's and
        // streaming apps' own mic capture while we record (Android 11+).
        using SetPrivacySensitive = void (*)(AAudioStreamBuilder*, bool);
        if (auto set = reinterpret_cast<SetPrivacySensitive>(dlsym(RTLD_DEFAULT, "AAudioStreamBuilder_setPrivacySensitive"))) set(builder, false);
        AAudioStreamBuilder_setDataCallback(builder, OnData, &capture->onSamples);
        AAudioStream* stream = nullptr;
        aaudio_result_t result = AAudioStreamBuilder_openStream(builder, &stream);
        AAudioStreamBuilder_delete(builder);
        if (result != AAUDIO_OK) {
            WARNING("Recording without the microphone: it could not open ({})", AAudio_convertResultToText(result));
            return nullptr;
        }
        capture->stream = stream;
        if (int const rate = AAudioStream_getSampleRate(stream); rate != sampleRate) {
            WARNING("Recording without the microphone: it runs at {} Hz, not {} Hz", rate, sampleRate);
            return nullptr;
        }
        if ((result = AAudioStream_requestStart(stream)) != AAUDIO_OK) {
            WARNING("Recording without the microphone: it could not start ({})", AAudio_convertResultToText(result));
            return nullptr;
        }
        return capture;
    }

    Capture::~Capture() {
        if (!stream) return;
        AAudioStream_requestStop(stream);
        AAudioStream_close(stream);  // no data callback runs after this returns
    }
}
