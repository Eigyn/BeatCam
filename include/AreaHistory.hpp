#pragma once

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "Canvas.hpp"

// Plain C++ (no il2cpp), so the tests build it too.
namespace BeatCam {
    class AreaHistory {
       public:
        struct Edit {
            std::string camera;
            CanvasLayout::Area before, after;
        };

        void Add(Edit edit) {
            edits.erase(edits.begin() + done, edits.end());
            edits.push_back(std::move(edit));
            ++done;
        }

        Edit const* ToUndo() const { return done > 0 ? &edits[done - 1] : nullptr; }
        Edit const* ToRedo() const { return done < edits.size() ? &edits[done] : nullptr; }
        void Undone() { --done; }
        void Redone() { ++done; }

        void Rename(std::string const& from, std::string const& to) {
            for (auto& edit : edits)
                if (edit.camera == from) edit.camera = to;
        }

        template <typename Exists>
        void Prune(Exists exists) {
            for (size_t i = edits.size(); i-- > 0;) {
                if (exists(edits[i].camera)) continue;
                edits.erase(edits.begin() + i);
                if (i < done) --done;
            }
        }

       private:
        std::vector<Edit> edits;
        size_t done = 0;  // the edits from here on are undone
    };
}
