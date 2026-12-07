#include "file_browser.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <system_error>

#include "cart_path.h"
#include "imgui.h"

namespace fs = std::filesystem;

namespace {
const char* kPopupId = "Open cartridge";

bool hasOpenableExtension(const std::string& name) {
    if (isAssemblySource(name)) return true;
    if (name.size() < 4) return false;
    std::string ext = name.substr(name.size() - 4);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return ext == ".cob";
}
}  // namespace

void FileBrowser::open(const std::string& startDir) {
    requestOpen_ = true;
    nameBuf_[0] = 0;
    changeDir(startDir.empty() ? fs::current_path().string() : startDir);
}

void FileBrowser::changeDir(const std::string& dir) {
    std::error_code ec;
    fs::path p = fs::weakly_canonical(fs::path(dir), ec);
    if (ec || !fs::is_directory(p, ec)) {
        error_ = "Not a folder: " + dir;
        return;
    }
    dir_ = p.string();
    error_.clear();
    selected_ = -1;
    refresh();
}

void FileBrowser::refresh() {
    entries_.clear();
    std::error_code ec;
    for (fs::directory_iterator it(dir_, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
         it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (name.empty() || name[0] == '.') continue;
        std::error_code ec2;
        const bool isDir = it->is_directory(ec2);
        if (!isDir && !showAll_ && !hasOpenableExtension(name)) continue;
        entries_.push_back({name, isDir});
    }
    if (ec) error_ = "Cannot list " + dir_ + ": " + ec.message();
    std::sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) {
        if (a.isDir != b.isDir) return a.isDir;
        return a.name < b.name;
    });
}

bool FileBrowser::draw(std::string& path) {
    if (requestOpen_) {
        ImGui::OpenPopup(kPopupId);
        requestOpen_ = false;
    }
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowSize(ImVec2(std::min(640.0f, vp->WorkSize.x - 40), std::min(460.0f, vp->WorkSize.y - 40)),
                             ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    bool chosen = false;
    if (!ImGui::BeginPopupModal(kPopupId, nullptr)) return false;

    if (ImGui::Button("Up")) changeDir(fs::path(dir_).parent_path().string());
    ImGui::SameLine();
    ImGui::TextUnformatted(dir_.c_str());
    if (!error_.empty()) ImGui::TextColored(ImVec4(1, 0.4f, 0.4f, 1), "%s", error_.c_str());

    const float footer = ImGui::GetFrameHeightWithSpacing() * 2 + ImGui::GetStyle().ItemSpacing.y;
    std::string enterDir;
    if (ImGui::BeginChild("entries", ImVec2(0, -footer), ImGuiChildFlags_Borders)) {
        for (int i = 0; i < int(entries_.size()); ++i) {
            const Entry& e = entries_[size_t(i)];
            const std::string label = e.isDir ? e.name + "/" : e.name;
            if (ImGui::Selectable(label.c_str(), selected_ == i, ImGuiSelectableFlags_AllowDoubleClick)) {
                selected_ = i;
                if (!e.isDir) std::snprintf(nameBuf_, sizeof nameBuf_, "%s", e.name.c_str());
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    if (e.isDir) {
                        enterDir = (fs::path(dir_) / e.name).string();
                    } else {
                        path = (fs::path(dir_) / e.name).string();
                        chosen = true;
                    }
                }
            }
        }
        if (entries_.empty()) ImGui::TextDisabled(showAll_ ? "(empty folder)" : "(no .cob or .asm files here)");
    }
    ImGui::EndChild();
    if (!enterDir.empty()) changeDir(enterDir);

    ImGui::SetNextItemWidth(-160);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();  // so a path can be typed straight away
    const bool submitted = ImGui::InputText("##name", nameBuf_, sizeof nameBuf_, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Checkbox("All files", &showAll_)) refresh();

    if ((ImGui::Button("Open", ImVec2(100, 0)) || submitted) && nameBuf_[0]) {
        fs::path p(nameBuf_);
        if (p.is_relative()) p = fs::path(dir_) / p;
        std::error_code ec;
        if (fs::is_directory(p, ec)) {
            changeDir(p.string());
            nameBuf_[0] = 0;
        } else {
            path = p.string();
            chosen = true;
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(100, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    if (chosen) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return chosen;
}
