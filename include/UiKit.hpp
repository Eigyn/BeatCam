#pragma once

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "HMUI/CurvedTextMeshPro.hpp"
#include "HMUI/SegmentedControlCell.hpp"
#include "HMUI/TableView.hpp"
#include "HMUI/TextSegmentedControl.hpp"
#include "HMUI/TextSegmentedControlCell.hpp"
#include "TMPro/FontStyles.hpp"
#include "TMPro/TextAlignmentOptions.hpp"
#include "TMPro/TextOverflowModes.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/RectOffset.hpp"
#include "UnityEngine/RectTransform.hpp"
#include "UnityEngine/TextAnchor.hpp"
#include "UnityEngine/UI/Button.hpp"
#include "UnityEngine/UI/ContentSizeFitter.hpp"
#include "UnityEngine/UI/HorizontalLayoutGroup.hpp"
#include "UnityEngine/UI/LayoutElement.hpp"
#include "UnityEngine/UI/VerticalLayoutGroup.hpp"
#include "bsml/shared/BSML-Lite.hpp"
#include "bsml/shared/BSML/Components/Backgroundable.hpp"
#include "bsml/shared/BSML/Components/CustomListTableData.hpp"
#include "bsml/shared/BSML/Components/ExternalComponents.hpp"
#include "bsml/shared/BSML/Components/ScrollView.hpp"

// Layout helpers shared by the BeatCam settings and the movement script studio.
namespace BeatCam::Ui {
    inline void Place(UnityEngine::RectTransform* rect, float x0, float y0, float x1, float y1) {
        rect->set_anchorMin(UnityEngine::Vector2(x0, y0));
        rect->set_anchorMax(UnityEngine::Vector2(x1, y1));
        rect->set_offsetMin(UnityEngine::Vector2(0, 0));
        rect->set_offsetMax(UnityEngine::Vector2(0, 0));
    }

    inline UnityEngine::RectTransform* Panel(UnityEngine::Transform* parent, float x0, float y0, float x1, float y1) {
        auto go = UnityEngine::GameObject::New_ctor(
            "BeatCam Panel", ArrayW<System::Type*>({static_cast<System::Type*>(csTypeOf(UnityEngine::RectTransform*))}));
        auto rect = go->GetComponent<UnityEngine::RectTransform*>();
        rect->SetParent(parent, false);
        Place(rect, x0, y0, x1, y1);
        return rect;
    }

    inline UnityEngine::UI::Button* Button(UnityEngine::Transform* parent, StringW text, float x0, float y0, float x1, float y1,
                                           std::function<void()> onClick) {
        auto button = BSML::Lite::CreateUIButton(parent, text, std::move(onClick));
        if (auto fitter = button->GetComponent<UnityEngine::UI::ContentSizeFitter*>()) fitter->set_enabled(false);
        Place(button->get_transform().cast<UnityEngine::RectTransform>(), x0, y0, x1, y1);
        return button;
    }

    inline void Hint(UnityEngine::Component* setting, std::string const& text) {
        BSML::Lite::AddHoverHint(setting->get_gameObject(), text);
    }

    // A name as typed on the keyboard, without the spaces around it.
    inline std::string Trim(StringW text) {
        if (!text) return {};
        auto const s = static_cast<std::string>(text);
        auto const start = s.find_first_not_of(' ');
        return start == std::string::npos ? std::string{} : s.substr(start, s.find_last_not_of(' ') - start + 1);
    }

    inline constexpr float kSettingWidth = 90;

    inline void RowButton(UnityEngine::GameObject* rows, StringW text, std::string const& hint, std::function<void()> onClick,
                          bool wide = false) {
        auto button = BSML::Lite::CreateUIButton(rows, text, std::move(onClick));
        auto layout = button->get_gameObject()->AddComponent<UnityEngine::UI::LayoutElement*>();
        layout->set_preferredHeight(7);
        if (wide) layout->set_preferredWidth(kSettingWidth);
        Hint(button, hint);
    }

    inline HMUI::CurvedTextMeshPro* Label(UnityEngine::Transform* parent, StringW value, float size, float x0, float y0, float x1,
                                          float y1) {
        auto text = BSML::Lite::CreateText(parent, value, TMPro::FontStyles::Normal, size);
        Place(text->get_rectTransform().ptr(), x0, y0, x1, y1);
        text->set_alignment(TMPro::TextAlignmentOptions::Center);
        text->set_overflowMode(TMPro::TextOverflowModes::Ellipsis);
        text->set_richText(false);
        text->set_raycastTarget(false);
        return text;
    }

    inline void RowText(UnityEngine::GameObject* container, StringW value) {
        auto text = BSML::Lite::CreateText(container, value, TMPro::FontStyles::Normal, 3.1f);
        text->set_richText(false);
        auto layout = text->get_gameObject()->AddComponent<UnityEngine::UI::LayoutElement*>();
        layout->set_preferredHeight(7);
    }

    inline UnityEngine::GameObject* SettingsRows(UnityEngine::Transform* parent) {
        auto rows = BSML::Lite::CreateScrollView(parent);
        auto scroller = rows->GetComponent<BSML::ExternalComponents*>()->Get<BSML::ScrollView*>();
        Place(scroller->get_transform().cast<UnityEngine::RectTransform>(), 0, 0, 1, 1);
        scroller->ScrollTo(0, false);
        auto layout = rows->GetComponent<UnityEngine::UI::VerticalLayoutGroup*>();
        layout->set_childAlignment(UnityEngine::TextAnchor::UpperCenter);
        layout->set_childControlHeight(true);
        layout->set_childForceExpandHeight(false);
        layout->set_spacing(1);
        return layout->get_gameObject();
    }

    // Fills a panel, or is one 8-unit row of a vertical group.
    inline UnityEngine::GameObject* Row(UnityEngine::Transform* parent) {
        auto row = BSML::Lite::CreateHorizontalLayoutGroup(parent);
        if (auto fitter = row->GetComponent<UnityEngine::UI::ContentSizeFitter*>()) fitter->set_enabled(false);
        Place(row->get_transform().cast<UnityEngine::RectTransform>(), 0, 0, 1, 1);
        row->set_childControlWidth(true);
        row->set_childForceExpandWidth(true);
        row->set_childControlHeight(true);
        row->set_childForceExpandHeight(true);
        row->set_spacing(2);
        auto element = row->GetComponent<UnityEngine::UI::LayoutElement*>();
        if (!element) element = row->get_gameObject()->AddComponent<UnityEngine::UI::LayoutElement*>();
        element->set_preferredHeight(8);
        return row->get_gameObject();
    }

    inline void RemovePanel(SafePtrUnity<UnityEngine::GameObject>& panel) {
        if (!panel) return;
        panel->SetActive(false);
        UnityEngine::Object::Destroy(panel.ptr());
        panel.clear();
    }

    inline BSML::CustomListTableData* List(UnityEngine::RectTransform* parent, std::vector<std::string> const& items, int selected,
                                           std::function<void(int)> onSelect) {
        auto size = parent->get_rect();
        auto list = BSML::Lite::CreateScrollableList(parent, UnityEngine::Vector2(0, 0),
                                                     UnityEngine::Vector2(size.m_Width, size.m_Height), std::move(onSelect));
        auto column = list->get_transform()->get_parent().cast<UnityEngine::RectTransform>();
        if (auto fitter = column->GetComponent<UnityEngine::UI::ContentSizeFitter*>()) fitter->set_enabled(false);
        Place(column, 0, 0, 1, 1);
        list->set_listStyle(BSML::CustomListTableData::ListStyle::Simple);
        list->expandCell = true;
        list->cellSize = 8;
        for (auto const& item : items) list->data->Add(BSML::CustomCellInfo::construct(item));
        list->tableView->ReloadData();
        if (selected >= 0 && size_t(selected) < items.size()) {
            list->tableView->SelectCellWithIdx(selected, false);
            list->tableView->ScrollToCellWithIdx(selected, HMUI::TableView::ScrollPositionType::Center, false);
        }
        return list;
    }

    // byText: a cell's width follows its label's length, for labels too long for an equal share.
    inline void FitCells(HMUI::TextSegmentedControl* control, UnityEngine::Vector2 size, float fontSize = 0, bool byText = false) {
        auto rect = control->get_transform().cast<UnityEngine::RectTransform>();
        if (auto fitter = rect->GetComponent<UnityEngine::UI::ContentSizeFitter*>()) fitter->set_enabled(false);
        auto cells = ListW<UnityW<HMUI::SegmentedControlCell>>(control->_cells);
        if (fontSize > 0)
            for (auto cell : cells)
                if (auto text = il2cpp_utils::try_cast<HMUI::TextSegmentedControlCell>(cell.ptr())) (*text)->set_fontSize(fontSize);
        auto layout = rect->GetComponent<UnityEngine::UI::HorizontalLayoutGroup*>();
        if (!layout || cells.empty()) return;
        layout->set_childControlWidth(true);
        layout->set_childForceExpandWidth(true);
        layout->set_childControlHeight(true);
        layout->set_childForceExpandHeight(true);
        auto const pad = layout->get_padding();
        float const available = size.x - pad->get_horizontal() - layout->get_spacing() * (cells.size() - 1);
        auto share = [byText](HMUI::SegmentedControlCell* cell) {
            auto const text = byText ? il2cpp_utils::try_cast<HMUI::TextSegmentedControlCell>(cell) : std::nullopt;
            return text ? float(static_cast<std::string>((*text)->get_text()).size() + 6) : 1.0f;  // 6 for the space around it
        };
        float total = 0;
        for (auto cell : cells) total += share(cell.ptr());
        for (auto cell : cells) {
            auto element = cell->GetComponent<UnityEngine::UI::LayoutElement*>();
            if (!element) element = cell->get_gameObject()->AddComponent<UnityEngine::UI::LayoutElement*>();
            element->set_minWidth(0);
            element->set_preferredWidth(available * share(cell.ptr()) / total);
            element->set_flexibleWidth(1);
            element->set_minHeight(0);
            element->set_preferredHeight(size.y - pad->get_vertical());
        }
    }

    inline constexpr float kSubTabRaise = 2.5f;  // above the top of their page

    inline void SubTabBar(UnityEngine::RectTransform* parent, std::vector<std::string_view> names, float height, int selected,
                          std::function<void(int)> onSelect, bool byText = false) {
        auto control = BSML::Lite::CreateTextSegmentedControl(parent, UnityEngine::Vector2(0, 0), UnityEngine::Vector2(0, height),
                                                              std::span<std::string_view>(names), std::move(onSelect));
        auto rect = control->get_transform().cast<UnityEngine::RectTransform>();
        rect->set_anchorMin(UnityEngine::Vector2(.03f, 1));
        rect->set_anchorMax(UnityEngine::Vector2(.97f, 1));
        rect->set_pivot(UnityEngine::Vector2(.5f, 1));
        rect->set_anchoredPosition(UnityEngine::Vector2(0, kSubTabRaise));
        rect->set_sizeDelta(UnityEngine::Vector2(0, height));
        FitCells(control, UnityEngine::Vector2(parent->get_rect().get_width() * .94f, height), 3.2f, byText);
        control->SelectCellWithNumber(selected);
        control->get_gameObject()->AddComponent<BSML::Backgroundable*>()->ApplyBackground("round-rect-panel");
    }

    // tests/RuntimeChecks.ps1 builds this file from here to its end.
    inline void Choice(UnityEngine::Transform* parent, StringW label, std::string const& hint, std::vector<std::string> options,
                       size_t current, std::function<void(size_t)> onPick) {
        if (options.empty()) return;
        for (size_t i = 0; i < options.size(); ++i) {
            auto const name = options[i];
            for (int suffix = 2; std::find(options.begin(), options.begin() + i, options[i]) != options.begin() + i; ++suffix)
                options[i] = name + " (" + std::to_string(suffix) + ")";
        }
        auto values = std::make_shared<std::vector<std::string>>(std::move(options));
        std::vector<std::string_view> labels(values->begin(), values->end());
        auto dropdown = BSML::Lite::CreateDropdown(parent, label, labels[std::min(current, labels.size() - 1)], labels,
                                                   [values, onPick = std::move(onPick)](StringW item) {
            auto it = std::ranges::find(*values, static_cast<std::string>(item));
            if (it != values->end()) onPick(size_t(it - values->begin()));
        });
        Hint(dropdown, hint);
    }
}
