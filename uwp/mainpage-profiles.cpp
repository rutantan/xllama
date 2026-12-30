// Copyright (c) 2024 Gianluca Mazza
// SPDX-License-Identifier: MIT
//
// MainPageController: chat profiles (chat_profile.h), the profile list and its
// editor. Shared includes and helpers are in mainpage-internal.h.

#include "mainpage-internal.h"

#ifdef XLLAMA_UWP

    #include "xllama/atomic_file.h"

namespace xllama {

const std::string& MainPageController::ActiveSystemPrompt() const {
    const auto* profile = m_profiles.find(m_profile_id);
    return profile ? profile->system_prompt : m_system_prompt;
}

std::wstring MainPageController::ProfileName(const std::string& id) const {
    const auto* profile = m_profiles.find(id);
    return ::xllama::utf8_to_wstring(profile ? profile->name : ::xllama::kDefaultProfileName);
}

void MainPageController::LoadProfiles() {
    if (const auto text = ::xllama::read_local_file(::xllama::kProfilesFileName)) {
        auto loaded = ::xllama::parse_chat_profiles(*text);
        if (!loaded.error.empty()) {
            const bool kept = ::xllama::write_local_text(::xllama::kProfilesBackupFileName, *text);
            log_output("[xllama] profiles: " + loaded.error +
                       (kept ? "; original kept as profiles.bad.json\n"
                             : "; the original could not be copied\n"));
        }
        m_profiles = std::move(loaded.profiles);
    }
    m_profile_id = m_profiles.selected;
    UpdateProfileButton();
}

bool MainPageController::StoreProfiles(::xllama::ChatProfiles next) {
    const std::filesystem::path path(
        local_wpath(::xllama::utf8_to_wstring(::xllama::kProfilesFileName).c_str()));
    if (!::xllama::replace_file_bytes(path, ::xllama::format_chat_profiles(next))) {
        log_output("[xllama] profiles: cannot write profiles.json\n");
        SetStatus(L"Could not save profiles", StatusKind::Error);
        return false;
    }
    m_profiles = std::move(next);
    return true;
}

void MainPageController::UpdateProfileButton() {
    const std::wstring label = L"Profile: " + ProfileName(m_profile_id);
    TextBlock text;
    text.Text(label);
    text.FontSize(16);
    text.MaxWidth(300);
    text.TextTrimming(TextTrimming::CharacterEllipsis);
    m_profileButton.Content(text);
    winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(m_profileButton, label);
}

void MainPageController::SelectProfile(const std::string& id) {
    if (m_is_running.load())
        return;
    if (id != m_profile_id && !m_current.messages.empty()) {
        // A chat keeps the profile it was held with: switching starts a new one.
        NewChat();
        if (!m_current.messages.empty())
            return; // the chat could not be saved; NewChat said so
    }
    if (id != m_profile_id)
        m_kv_valid = false; // the resident KV starts with the other system prompt
    m_profile_id = id;
    UpdateProfileButton();
    if (m_profiles.selected != id) {
        auto next = m_profiles;
        next.selected = id;
        if (!StoreProfiles(std::move(next)))
            return;
    }
    SetStatus(L"Profile: " + ProfileName(id));
}

winrt::fire_and_forget MainPageController::ShowProfiles() {
    auto self = shared_from_this();
    if (m_is_running.load() || m_pane_open.load())
        co_return;

    // Row 0 is Default. The list follows the History dialog, whose comments give
    // the reasons: A acts on the row, letter buttons do the rest (pad focus never
    // reaches a button inside a row), and handlers hold the dialog weakly (#219).
    enum class Action { None, Select, Edit, Delete };
    struct Choice {
        Action action = Action::None;
        std::string id;
    };
    auto choice = std::make_shared<Choice>();
    auto ids = std::make_shared<std::vector<std::string>>();
    ids->push_back({});
    for (const auto& p : m_profiles.items)
        ids->push_back(p.id);

    ContentDialog dlg;
    dlg.Title(winrt::box_value(L"Profiles"));
    dlg.XamlRoot(m_root.XamlRoot());
    ApTrackDialog(dlg);
    auto weak_dlg = winrt::make_weak(dlg);
    auto finish = [choice, weak_dlg](Action action, const std::string& id) {
        *choice = {action, id};
        if (auto d = weak_dlg.get())
            d.Hide();
    };

    ListView lv;
    lv.SelectionMode(ListViewSelectionMode::Single);
    lv.IsItemClickEnabled(true);
    lv.MaxHeight(340);
    lv.Width(500);
    int current_row = 0;
    for (size_t i = 0; i < ids->size(); ++i) {
        const std::string id = (*ids)[i];
        if (id == m_profile_id)
            current_row = static_cast<int>(i);
        const auto* profile = m_profiles.find(id);

        Grid row;
        row.Width(456);
        ColumnDefinition text_col;
        text_col.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
        ColumnDefinition button_col;
        button_col.Width(GridLengthHelper::Auto());
        row.ColumnDefinitions().Append(text_col);
        row.ColumnDefinitions().Append(button_col);

        StackPanel text;
        text.VerticalAlignment(VerticalAlignment::Center);
        TextBlock name;
        name.FontSize(16);
        name.TextTrimming(TextTrimming::CharacterEllipsis);
        name.Text((id == m_profile_id ? L"\u25CF " : L"") + ProfileName(id));
        TextBlock preview;
        preview.FontSize(14);
        preview.Opacity(0.85);
        preview.MaxLines(1);
        preview.TextWrapping(TextWrapping::NoWrap);
        preview.TextTrimming(TextTrimming::CharacterEllipsis);
        std::wstring prompt =
            ::xllama::utf8_to_wstring(profile ? profile->system_prompt : m_system_prompt);
        std::replace_if(
            prompt.begin(), prompt.end(), [](wchar_t c) { return c == L'\r' || c == L'\n'; }, L' ');
        preview.Text(prompt.empty() ? std::wstring(L"(no system prompt)") : prompt);
        text.Children().Append(name);
        text.Children().Append(preview);
        row.Children().Append(text);

        StackPanel buttons;
        buttons.Orientation(Orientation::Horizontal);
        Grid::SetColumn(buttons, 1);
        auto add_button = [&](const wchar_t* glyph, const std::wstring& label, Action action) {
            Button b;
            b.Content(winrt::box_value(glyph));
            b.Width(48);
            b.Margin(ThicknessHelper::FromLengths(8, 0, 0, 0));
            winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetName(b, label);
            b.Click([finish, action, id](IInspectable const&, RoutedEventArgs const&) {
                finish(action, id);
            });
            buttons.Children().Append(b);
        };
        add_button(L"\u270E", L"Edit " + ProfileName(id), Action::Edit);
        if (profile)
            add_button(L"\u2715", L"Delete " + ProfileName(id), Action::Delete);
        row.Children().Append(buttons);
        lv.Items().Append(row);
    }
    lv.SelectedIndex(current_row);

    lv.ItemClick([finish, ids](IInspectable const& sender, ItemClickEventArgs const& args) {
        uint32_t i = 0;
        if (sender.as<ListView>().Items().IndexOf(args.ClickedItem(), i) && i < ids->size())
            finish(Action::Select, (*ids)[i]);
    });
    lv.AddHandler(
        UIElement::KeyDownEvent(),
        winrt::box_value(winrt::Windows::UI::Xaml::Input::KeyEventHandler(
            [finish, ids](IInspectable const& sender,
                          winrt::Windows::UI::Xaml::Input::KeyRoutedEventArgs const& e) {
                using winrt::Windows::System::VirtualKey;
                const bool edit = e.Key() == VirtualKey::GamepadY || e.Key() == VirtualKey::F2;
                const bool erase = e.Key() == VirtualKey::GamepadX || e.Key() == VirtualKey::Delete;
                if (!edit && !erase)
                    return;
                auto node = e.OriginalSource().try_as<DependencyObject>();
                while (node && !node.try_as<ListViewItem>())
                    node = winrt::Windows::UI::Xaml::Media::VisualTreeHelper::GetParent(node);
                if (!node)
                    return;
                const int i = sender.as<ListView>().IndexFromContainer(node);
                if (i < 0 || i >= static_cast<int>(ids->size()))
                    return;
                e.Handled(true);
                const std::string& id = (*ids)[static_cast<size_t>(i)];
                if (erase && id.empty())
                    return; // Default cannot be deleted
                finish(edit ? Action::Edit : Action::Delete, id);
            })),
        true);
    dlg.Opened([weak_lv = winrt::make_weak(lv), current_row](ContentDialog const&,
                                                             ContentDialogOpenedEventArgs const&) {
        auto list = weak_lv.get();
        if (!list)
            return;
        if (auto row = list.ContainerFromIndex(current_row).try_as<Control>())
            row.Focus(FocusState::Keyboard);
        else
            list.Focus(FocusState::Keyboard);
    });

    TextBlock hint;
    hint.Text(L"(A) use  \u2022  (Y) edit  \u2022  (X) delete  \u2022  (B) close\n"
              L"Another profile starts a new chat. This one stays in History.");
    hint.FontSize(14);
    hint.Opacity(0.85);
    hint.TextWrapping(TextWrapping::Wrap);
    hint.Margin(ThicknessHelper::FromLengths(0, 8, 0, 0));
    StackPanel content;
    content.Children().Append(lv);
    content.Children().Append(hint);
    dlg.Content(content);
    dlg.PrimaryButtonText(L"New profile");
    dlg.CloseButtonText(L"Close");

    if (co_await dlg.ShowAsync() == ContentDialogResult::Primary) {
        EditProfile({}, /*create=*/true);
        co_return;
    }
    switch (choice->action) {
    case Action::None:
        break;
    case Action::Select:
        SelectProfile(choice->id);
        break;
    case Action::Edit:
        EditProfile(choice->id, /*create=*/false);
        break;
    case Action::Delete:
        DeleteProfile(choice->id);
        break;
    }
}

winrt::fire_and_forget MainPageController::EditProfile(std::string id, bool create) {
    auto self = shared_from_this();
    const bool is_default = !create && id.empty();
    const auto* existing = m_profiles.find(id);

    TextBox nameBox;
    prepare_pad_text_box(nameBox);
    nameBox.Header(winrt::box_value(L"Name"));
    nameBox.FontSize(16);
    nameBox.MaxLength(static_cast<int32_t>(::xllama::kProfileNameMaxLength));
    if (!create)
        nameBox.Text(ProfileName(id));
    nameBox.IsEnabled(!is_default);
    TextBlock nameError = field_error_line();

    TextBox promptBox;
    prepare_pad_text_box(promptBox);
    promptBox.Header(winrt::box_value(L"System prompt"));
    promptBox.PlaceholderText(L"Instructions the model reads before every chat");
    promptBox.AcceptsReturn(true);
    promptBox.TextWrapping(TextWrapping::Wrap);
    promptBox.FontSize(16);
    promptBox.MinHeight(140);
    promptBox.MaxHeight(220);
    promptBox.Margin(ThicknessHelper::FromLengths(0, 12, 0, 0));
    promptBox.IsFocusEngagementEnabled(true);
    if (!create)
        promptBox.Text(
            ::xllama::utf8_to_wstring(existing ? existing->system_prompt : m_system_prompt));

    TextBlock note;
    note.Text(L"A prompt changes how the model answers. It does not add abilities: the model has "
              L"no internet access.");
    note.FontSize(14);
    note.Opacity(0.85);
    note.TextWrapping(TextWrapping::Wrap);
    note.Margin(ThicknessHelper::FromLengths(0, 8, 0, 0));

    StackPanel panel;
    panel.Children().Append(nameBox);
    panel.Children().Append(nameError);
    panel.Children().Append(promptBox);
    panel.Children().Append(note);
    ScrollViewer scroll;
    scroll.Content(panel);
    scroll.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);

    ContentDialog dlg;
    dlg.Title(winrt::box_value(create ? L"New profile" : L"Edit profile"));
    dlg.Content(scroll);
    dlg.PrimaryButtonText(L"Save");
    dlg.CloseButtonText(L"Cancel");
    dlg.XamlRoot(m_root.XamlRoot());
    ApTrackDialog(dlg);
    if (!is_default) {
        auto name_error = [profiles = m_profiles, id](std::string const& name) {
            return ::xllama::profile_name_error(profiles, name, id);
        };
        revalidate_on_edit(nameBox, nameError, [name_error](std::string const& name) {
            return name_error(name).empty();
        });
        dlg.PrimaryButtonClick(
            [nameBox, nameError, name_error](ContentDialog const&,
                                             ContentDialogButtonClickEventArgs const& args) {
                const std::string why =
                    name_error(::xllama::wstring_to_utf8(std::wstring(nameBox.Text().c_str())));
                if (why.empty())
                    return;
                args.Cancel(true);
                refuse_field(nameBox, nameError, ::xllama::utf8_to_wstring(why));
            });
    }

    if (co_await dlg.ShowAsync() != ContentDialogResult::Primary)
        co_return;

    const std::string prompt = ::xllama::wstring_to_utf8(std::wstring(promptBox.Text().c_str()));
    if (is_default) {
        m_system_prompt = prompt;
        SaveSettings();
        SetStatus(L"Default profile saved");
        co_return;
    }
    if (create)
        id = xllama::ui::ChatHistory::NewId();
    auto next = m_profiles;
    next.put({id,
              ::xllama::trim_profile_name(
                  ::xllama::wstring_to_utf8(std::wstring(nameBox.Text().c_str()))),
              prompt});
    if (!StoreProfiles(std::move(next)))
        co_return;
    if (create) {
        SelectProfile(id); // it was made to be used
        co_return;
    }
    if (id == m_profile_id)
        m_kv_valid = false; // re-read the edited prompt on the next turn
    UpdateProfileButton();
    SetStatus(L"Profile saved: " + ProfileName(id));
}

winrt::fire_and_forget MainPageController::DeleteProfile(std::string id) {
    auto self = shared_from_this();
    const std::wstring name = ProfileName(id);
    ContentDialog confirm;
    confirm.Title(winrt::box_value(L"Delete profile?"));
    TextBlock body;
    body.TextWrapping(TextWrapping::Wrap);
    body.Text(L"This will permanently delete \u201C" + name +
              L"\u201D. Its chats stay in History and continue with the Default profile.");
    confirm.Content(body);
    confirm.PrimaryButtonText(L"Delete");
    confirm.CloseButtonText(L"Cancel");
    confirm.XamlRoot(m_root.XamlRoot());
    ApTrackDialog(confirm);
    if (co_await confirm.ShowAsync() != ContentDialogResult::Primary)
        co_return;
    auto next = m_profiles;
    next.erase(id);
    if (!StoreProfiles(std::move(next)))
        co_return;
    if (id == m_profile_id) {
        m_profile_id.clear();
        m_kv_valid = false;
        UpdateProfileButton();
    }
    SetStatus(L"Profile deleted: " + name);
}

} // namespace xllama

#endif // XLLAMA_UWP
