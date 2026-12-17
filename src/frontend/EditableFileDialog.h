#pragma once
#include "ImGuiFileDialog.h"
#include <algorithm>

// Keep the filename editor independent of dialog validation. In particular,
// Enter in the editor is not permission to create/truncate a host file.
class EditableFileDialog : public IGFD::FileDialog {
protected:
    void m_DrawContent() override {
        // IGFD normally sizes the list from the previous frame's footer.
        // Reserve the two rows even on the first frame and after resizing.
        m_FileDialogInternal.footerHeight=2*ImGui::GetFrameHeightWithSpacing()+
            ImGui::GetStyle().ItemSpacing.y;
        IGFD::FileDialog::m_DrawContent();
    }

    bool m_DrawFooter() override {
        auto& dialog=m_FileDialogInternal;
        auto& files=dialog.fileManager;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(files.dLGDirectoryMode?"Directory Path : ":"File Name : ");
        ImGui::SameLine();
        float width=ImGui::GetContentRegionAvail().x;
        if(!files.dLGDirectoryMode)
            width-=dialog.filterManager.GetFilterComboBoxWidth()+ImGui::GetStyle().ItemSpacing.x;
        ImGui::SetNextItemWidth(std::max(1.0f,width));
        const auto flags=(dialog.getDialogConfig().flags & ImGuiFileDialogFlags_ReadOnlyFileNameField)
            ? ImGuiInputTextFlags_ReadOnly : ImGuiInputTextFlags_None;
        ImGui::InputText("##FileName",files.fileNameBuffer,sizeof(files.fileNameBuffer),flags);
        dialog.fileInputIsActive=ImGui::IsItemActive();
        dialog.filterManager.DrawFilterComboBox(dialog);

        // Keep both buttons present even when the name is empty, to avoid
        // relocating Cancel while the user clears or types a filename.
        const bool valid=(dialog.canWeContinue && files.fileNameBuffer[0]) ||
            (dialog.getDialogConfig().flags & ImGuiFileDialogFlags_OptionalFileName);
        ImGui::BeginDisabled(!valid);
        const bool confirm=ImGui::Button("OK##validationdialog");
        ImGui::EndDisabled();
        ImGui::SameLine();
        const bool cancel=ImGui::Button("Cancel##validationdialog") || dialog.needToExitDialog;
        // A deliberate double-click on a file keeps the existing selection
        // shortcut; editing the field itself must never confirm the dialog.
        dialog.isOk=valid && !cancel &&
            (confirm || (dialog.isOk && !dialog.fileInputIsActive));
        return cancel || dialog.isOk;
    }
};
