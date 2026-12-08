// Copyright (c) 2014, Thomas Goyne <plorkyeran@aegisub.org>
//
// Permission to use, copy, modify, and distribute this software for any
// purpose with or without fee is hereby granted, provided that the above
// copyright notice and this permission notice appear in all copies.
//
// THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
// WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
// MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
// ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
// WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
// ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
// OR IN CONNECTION WITH THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
// POSSIBILITY OF SUCH DAMAGE.
//
// Aegisub Project http://www.aegisub.org/

#include "text_selection_controller.h"

#include <algorithm>
#include <wx/stc/stc.h>

void TextSelectionController::SetControl(wxStyledTextCtrl *new_ctrl) {
	SetControls(new_ctrl, nullptr);
}

void TextSelectionController::SetControls(wxStyledTextCtrl *primary, wxStyledTextCtrl *secondary) {
	if (ctrl)
		ctrl->Unbind(wxEVT_STC_UPDATEUI, &TextSelectionController::UpdateUI, this);
	if (secondary_ctrl)
		secondary_ctrl->Unbind(wxEVT_STC_UPDATEUI, &TextSelectionController::UpdateUI, this);

	ctrl = primary;
	secondary_ctrl = secondary;

	if (ctrl)
		ctrl->Bind(wxEVT_STC_UPDATEUI, &TextSelectionController::UpdateUI, this);
	if (secondary_ctrl)
		secondary_ctrl->Bind(wxEVT_STC_UPDATEUI, &TextSelectionController::UpdateUI, this);
}

TextSelectionController::~TextSelectionController() {
	if (ctrl) ctrl->Unbind(wxEVT_STC_UPDATEUI, &TextSelectionController::UpdateUI, this);
	if (secondary_ctrl) secondary_ctrl->Unbind(wxEVT_STC_UPDATEUI, &TextSelectionController::UpdateUI, this);
}

#define GET(var, new_value) do { \
	int tmp = new_value;      \
	if (tmp != var) {         \
		var = tmp;            \
		changed = true;       \
	}                         \
} while(false)

void TextSelectionController::UpdateUI(wxStyledTextEvent &evt) {
	if (changing) return;

	wxStyledTextCtrl *source = static_cast<wxStyledTextCtrl *>(evt.GetEventObject());
	if (!source) source = ctrl;
	if (!source) return;

	int offset = 0;
	if (source == secondary_ctrl && ctrl)
		offset = ctrl->GetLength() + 3; // 加上左側繁體長度與 "|||" (3 bytes)

	bool changed = false;
	GET(insertion_point, source->GetInsertionPoint() + offset);
	if (evt.GetUpdated() & wxSTC_UPDATE_SELECTION) {
		GET(selection_start, source->GetSelectionStart() + offset);
		GET(selection_end, source->GetSelectionEnd() + offset);
	}
	else {
		GET(selection_start, insertion_point);
		GET(selection_end, insertion_point);
	}
	if (changed) AnnounceSelectionChanged();
}

void TextSelectionController::SetInsertionPoint(int position) {
	changing = true;
	insertion_point = position;
	if (ctrl) {
		int primary_len = ctrl->GetLength();
		if (secondary_ctrl && secondary_ctrl->IsShown() && position >= primary_len + 3) {
			int local_pos = std::max(0, position - (primary_len + 3));
			secondary_ctrl->SetInsertionPoint(local_pos);
		}
		else {
			ctrl->SetInsertionPoint(position);
		}
	}
	changing = false;
	AnnounceSelectionChanged();
}

void TextSelectionController::SetSelection(int start, int end) {
	changing = true;
	selection_start = start;
	selection_end = end;
	insertion_point = end;

	if (ctrl) {
		int primary_len = ctrl->GetLength();
		if (secondary_ctrl && secondary_ctrl->IsShown() && start >= primary_len + 3) {
			// 清除上框選取反白，並將反白精準套用到下框簡體欄
			int p_cur = ctrl->GetCurrentPos();
			ctrl->SetSelection(p_cur, p_cur);

			int local_start = std::max(0, start - (primary_len + 3));
			int local_end = std::max(local_start, end - (primary_len + 3));
			secondary_ctrl->SetSelection(local_start, local_end);
		}
		else {
			// 若下框顯示中，清除下框選取反白，並將反白套用到上框繁體欄
			if (secondary_ctrl && secondary_ctrl->IsShown()) {
				int s_cur = secondary_ctrl->GetCurrentPos();
				secondary_ctrl->SetSelection(s_cur, s_cur);
			}
			ctrl->SetSelection(start, end);
		}
	}

	changing = false;
	AnnounceSelectionChanged();
}

void TextSelectionController::CommitStagedChanges() {
	if (has_staged_selection) {
		if (staged_selection_start <= staged_selection_end) {
			SetSelection(staged_selection_start, staged_selection_end);
		} else {
			// commit some crimes to get this to work in all cases
			SetInsertionPoint(staged_selection_end == 0 ? staged_selection_start : 0);
			SetSelection(staged_selection_start, staged_selection_start);
			SetInsertionPoint(staged_selection_end);
		}
		has_staged_selection = false;
	}
}
