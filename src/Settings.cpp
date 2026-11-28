#include "Settings.hpp"

#include "Config.hpp"
#include "HMUI/ViewController.hpp"
#include "UnityEngine/Transform.hpp"
#include "bsml/shared/BSML-Lite.hpp"
#include "bsml/shared/BSML.hpp"

namespace BeatCam::Settings {
    namespace {
        // Re-read before each change, so edits made to BeatCam.json by hand are kept.
        template <typename F>
        void Update(F&& change) {
            Config c = LoadConfig();
            change(c);
            SaveConfig(c);
        }

        void DidActivate(HMUI::ViewController* self, bool firstActivation, bool, bool) {
            if (!firstActivation) return;
            Config const c = LoadConfig();
            auto container = BSML::Lite::CreateScrollableSettingsContainer(self->get_transform());
            BSML::Lite::CreateToggle(container, "Record songs", c.enabled, [](bool v) { Update([v](Config& c) { c.enabled = v; }); });
            BSML::Lite::CreateToggle(container, "Record game audio", c.audio, [](bool v) { Update([v](Config& c) { c.audio = v; }); });
            BSML::Lite::CreateText(container, "Each song is recorded to " + c.outputDir +
                                                  ". Cameras are in Mods/BeatCam/Cameras, in Camera2's format; Camera2 PC"
                                                  " camera, scene and movement script files can be copied there as they are.",
                                   3.0f);
        }
    }

    // A main-menu button rather than a Mod Settings page: this grows into the camera editor.
    void Register() { BSML::Register::RegisterMainMenu("BeatCam", "BeatCam", "Third-person camera recording", DidActivate); }
}
