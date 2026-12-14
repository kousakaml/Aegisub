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
// WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
// CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
// ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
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

	// 雙框模式下，忽略非目前選取所在控制項的 UI 事件，避免雙框互相覆蓋索引
	if (secondary_ctrl && ctrl) {
		int primary_len = ctrl->GetLength();
		bool sel_in_secondary = (selection_start >= primary_len + 3);
		if (source == secondary_ctrl && !sel_in_secondary && !secondary_ctrl->HasFocus())
			return;
		if (source == ctrl && sel_in_secondary && !ctrl->HasFocus())
			return;
	}

	int offset = 0;
	if (source == secondary_ctrl && ctrl)
		offset = ctrl->GetLength() + 3; // 左側繁體長度 + "|||" (3 bytes)

	int new_ins = source->GetInsertionPoint() + offset;
	int new_start = new_ins;
	int new_end = new_ins;
	if (evt.GetUpdated() & wxSTC_UPDATE_SELECTION) {
		new_start = source->GetSelectionStart() + offset;
		new_end = source->GetSelectionEnd() + offset;
	}

	// 若目前控制項本身仍有非空反白（例如搜尋引擎剛設定好選取，但收到焦點切換的純游標事件），保留原選取區間
	int local_sel_s = source->GetSelectionStart();
	int local_sel_e = source->GetSelectionEnd();
	if (local_sel_s != local_sel_e) {
		new_start = local_sel_s + offset;
		new_end = local_sel_e + offset;
	}

	bool changed = false;
	GET(insertion_point, new_ins);
	GET(selection_start, new_start);
	GET(selection_end, new_end);
	if (changed) AnnounceSelectionChanged();
}

void TextSelectionController::SetInsertionPoint(int position) {
	changing = true;
	insertion_point = position;
	selection_start = position;
	selection_end = position;

	if (ctrl) {
		int primary_len = ctrl->GetLength();
		if (secondary_ctrl && position >= primary_len + 3) {
			int local_pos = std::max(0, position - (primary_len + 3));
			secondary_ctrl->SetInsertionPoint(local_pos);
			secondary_ctrl->SetSelection(local_pos, local_pos);
		}
		else {
			ctrl->SetInsertionPoint(position);
			ctrl->SetSelection(position, position);
		}
	}
	changing = false;
	AnnounceSelectionChanged();
}

void TextSelectionController::SetSelection(int start, int end) {
	changing = true;
	int lo = std::min(start, end);
	int hi = std::max(start, end);
	selection_start = lo;
	selection_end = hi;
	insertion_point = end;

	if (ctrl) {
		int primary_len = ctrl->GetLength();
		if (secondary_ctrl && lo >= primary_len + 3) {
			// 清除上框反白
			int p_cur = ctrl->GetCurrentPos();
			ctrl->SetSelection(p_cur, p_cur);

			// 將反白精準套用到下框簡體欄（不搶奪焦點以免觸發非同步 UPDATEUI 洗掉選取）
			int local_start = std::max(0, start - (primary_len + 3));
			int local_end = std::max(0, end - (primary_len + 3));
			secondary_ctrl->SetSelection(local_start, local_end);
		}
		else {
			// 清除下框反白
			if (secondary_ctrl) {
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
		SetSelection(staged_selection_start, staged_selection_end);
		has_staged_selection = false;
	}
}
