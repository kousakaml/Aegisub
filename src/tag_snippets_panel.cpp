#include "tag_snippets_panel.h"

#include "ass_dialogue.h"
#include "ass_file.h"
#include "compat.h"
#include "frame_main.h"
#include "include/aegisub/context.h"
#include "options.h"
#include "selection_controller.h"
#include "utils.h"

#include <wx/button.h>
#include <wx/choice.h>
#include <wx/dialog.h>
#include <wx/filename.h>
#include <wx/listbox.h>
#include <wx/msgdlg.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/statbox.h>
#include <wx/stattext.h>
#include <wx/stdpaths.h>
#include <wx/textctrl.h>
#include <wx/textdlg.h>

#include <fstream>
#include <memory>
#include <sstream>

namespace {
// 簡單的文字轉義，方便用純文字行安全儲存（支援多行標籤與中文）
std::string escape_str(std::string const& s) {
	std::string out;
	out.reserve(s.size());
	for (char c : s) {
		switch (c) {
			case '\\': out += "\\\\"; break;
			case '\t': out += "\\t";  break;
			case '\n': out += "\\n";  break;
			case '\r': break;
			default:   out += c;      break;
		}
	}
	return out;
}

std::string unescape_str(std::string const& s) {
	std::string out;
	out.reserve(s.size());
	for (size_t i = 0; i < s.size(); ++i) {
		if (s[i] == '\\' && i + 1 < s.size()) {
			char n = s[i + 1];
			if (n == '\\') { out += '\\'; ++i; }
			else if (n == 't') { out += '\t'; ++i; }
			else if (n == 'n') { out += '\n'; ++i; }
			else out += s[i];
		}
		else {
			out += s[i];
		}
	}
	return out;
}

std::string safe_get_opt_str(std::string const& key, std::string const& fallback) {
	try { return OPT_GET(key)->GetString(); }
	catch (...) { return fallback; }
}

void safe_set_opt_str(std::string const& key, std::string const& val) {
	try { OPT_SET(key)->SetString(val); }
	catch (...) {}
}

// 獨立的「標籤管理器」視窗（按 OK 才會真正儲存並套用到主面板，支援 Ctrl+Z 復原）
class TagSnippetsManagerDialog final : public wxDialog {
	struct UndoState {
		std::vector<TagSnippetCategory> cats;
		int cur_cat;
		int cur_item;
	};

	std::vector<TagSnippetCategory> cats;
	std::vector<UndoState> undo_stack;
	int cur_cat = 0;
	int cur_item = -1;
	bool updating_ui = false;

	wxChoice *cat_choice = nullptr;
	wxListBox *item_list = nullptr;
	wxTextCtrl *name_edit = nullptr;
	wxChoice *type_choice = nullptr;
	wxTextCtrl *content_edit = nullptr;

	void PushUndo() {
		if (undo_stack.size() >= 50)
			undo_stack.erase(undo_stack.begin());
		undo_stack.push_back({ cats, cur_cat, cur_item });
	}

	void DoUndo() {
		if (undo_stack.empty()) return;
		UndoState st = std::move(undo_stack.back());
		undo_stack.pop_back();
		cats = std::move(st.cats);
		cur_cat = st.cur_cat;
		cur_item = st.cur_item;
		RefreshCatChoice();
		RefreshItemList();
	}

	void RefreshCatChoice() {
		updating_ui = true;
		cat_choice->Clear();
		for (auto const& c : cats)
			cat_choice->Append(to_wx(c.name));
		if (cats.empty()) {
			cur_cat = -1;
		}
		else {
			if (cur_cat < 0 || cur_cat >= static_cast<int>(cats.size()))
				cur_cat = 0;
			cat_choice->SetSelection(cur_cat);
		}
		updating_ui = false;
	}

	void RefreshItemList() {
		updating_ui = true;
		item_list->Clear();
		if (cur_cat >= 0 && cur_cat < static_cast<int>(cats.size())) {
			for (auto const& it : cats[cur_cat].items)
				item_list->Append(to_wx(it.name));
			if (cur_item >= static_cast<int>(cats[cur_cat].items.size()))
				cur_item = static_cast<int>(cats[cur_cat].items.size()) - 1;
			if (cur_item >= 0)
				item_list->SetSelection(cur_item);
		}
		else {
			cur_item = -1;
		}
		updating_ui = false;
		RefreshEditors();
	}

	void RefreshEditors() {
		updating_ui = true;
		bool has_item = (cur_cat >= 0 && cur_cat < static_cast<int>(cats.size()) &&
			cur_item >= 0 && cur_item < static_cast<int>(cats[cur_cat].items.size()));
		name_edit->Enable(has_item);
		type_choice->Enable(has_item);
		content_edit->Enable(has_item);
		if (has_item) {
			auto const& it = cats[cur_cat].items[cur_item];
			name_edit->ChangeValue(to_wx(it.name));
			type_choice->SetSelection(static_cast<int>(it.type));
			content_edit->ChangeValue(to_wx(it.content));
		}
		else {
			name_edit->ChangeValue("");
			type_choice->SetSelection(0);
			content_edit->ChangeValue("");
		}
		updating_ui = false;
	}

public:
	TagSnippetsManagerDialog(wxWindow *parent, std::vector<TagSnippetCategory> initial_cats, int initial_cat)
		: wxDialog(parent, wxID_ANY, wxS("標籤管理器"), wxDefaultPosition, wxSize(660, 460), wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
		, cats(std::move(initial_cats))
		, cur_cat(initial_cat)
	{
		if (cats.empty()) {
			cats.push_back({ "預設分類", {} });
			cur_cat = 0;
		}

		auto *main_sizer = new wxBoxSizer(wxVERTICAL);

		// 上方：分類清單
		auto *cat_static = new wxStaticBoxSizer(wxHORIZONTAL, this, wxS("分類清單"));
		auto *cat_box = cat_static->GetStaticBox();
		cat_choice = new wxChoice(cat_box, wxID_ANY);
		auto *btn_cat_add = new wxButton(cat_box, wxID_ANY, wxS("新增"));
		auto *btn_cat_ren = new wxButton(cat_box, wxID_ANY, wxS("重新命名"));
		auto *btn_cat_del = new wxButton(cat_box, wxID_ANY, wxS("刪除"));

		cat_static->Add(cat_choice, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);
		cat_static->Add(btn_cat_add, 0, wxRIGHT, 4);
		cat_static->Add(btn_cat_ren, 0, wxRIGHT, 4);
		cat_static->Add(btn_cat_del, 0);
		main_sizer->Add(cat_static, 0, wxEXPAND | wxALL, 8);

		// 中間：標籤內容（左清單 + 右編輯）
		auto *item_static = new wxStaticBoxSizer(wxHORIZONTAL, this, wxS("標籤內容"));
		auto *item_box = item_static->GetStaticBox();

		auto *left_col = new wxBoxSizer(wxVERTICAL);
		item_list = new wxListBox(item_box, wxID_ANY, wxDefaultPosition, wxSize(200, 240));
		auto *left_btns = new wxBoxSizer(wxHORIZONTAL);
		auto *btn_up = new wxButton(item_box, wxID_ANY, wxS("▲"), wxDefaultPosition, wxSize(34, -1));
		auto *btn_dn = new wxButton(item_box, wxID_ANY, wxS("▼"), wxDefaultPosition, wxSize(34, -1));
		auto *btn_add = new wxButton(item_box, wxID_ANY, wxS("新增"), wxDefaultPosition, wxSize(52, -1));
		auto *btn_dup = new wxButton(item_box, wxID_ANY, wxS("複製"), wxDefaultPosition, wxSize(52, -1));
		auto *btn_del = new wxButton(item_box, wxID_ANY, wxS("刪除"), wxDefaultPosition, wxSize(52, -1));

		left_btns->Add(btn_up, 0, wxRIGHT, 2);
		left_btns->Add(btn_dn, 0, wxRIGHT, 6);
		left_btns->Add(btn_add, 0, wxRIGHT, 2);
		left_btns->Add(btn_dup, 0, wxRIGHT, 2);
		left_btns->Add(btn_del, 0);

		left_col->Add(item_list, 1, wxEXPAND | wxBOTTOM, 6);
		left_col->Add(left_btns, 0, wxEXPAND);

		auto *right_col = new wxBoxSizer(wxVERTICAL);
		right_col->Add(new wxStaticText(item_box, wxID_ANY, wxS("標籤名稱：")), 0, wxBOTTOM, 4);
		name_edit = new wxTextCtrl(item_box, wxID_ANY);
		right_col->Add(name_edit, 0, wxEXPAND | wxBOTTOM, 8);

		auto *type_row = new wxBoxSizer(wxHORIZONTAL);
		type_row->Add(new wxStaticText(item_box, wxID_ANY, wxS("類型：")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
		wxArrayString types;
		types.Add(wxS("特效標籤（插入開頭）"));
		types.Add(wxS("完整時間軸（基準平移插入）"));
		types.Add(wxS("純複製（複製到剪貼簿）"));
		type_choice = new wxChoice(item_box, wxID_ANY, wxDefaultPosition, wxDefaultSize, types);
		type_row->Add(type_choice, 1, wxEXPAND);
		right_col->Add(type_row, 0, wxEXPAND | wxBOTTOM, 8);

		right_col->Add(new wxStaticText(item_box, wxID_ANY, wxS("內容：")), 0, wxBOTTOM, 4);
		content_edit = new wxTextCtrl(item_box, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_MULTILINE);
		right_col->Add(content_edit, 1, wxEXPAND);

		item_static->Add(left_col, 0, wxEXPAND | wxRIGHT, 12);
		item_static->Add(right_col, 1, wxEXPAND);
		main_sizer->Add(item_static, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

		// 底部：確定 / 取消
		main_sizer->Add(CreateButtonSizer(wxOK | wxCANCEL), 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

		SetSizer(main_sizer);
		CenterOnParent();

		// 視窗內支援 Ctrl+Z 復原列表操作（輸入框焦點時仍使用文字框原本的復原）
		Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent &evt) {
			if (evt.ControlDown() && !evt.ShiftDown() && (evt.GetKeyCode() == 'Z' || evt.GetKeyCode() == 'z')) {
				wxWindow *focused = wxWindow::FindFocus();
				if (focused != name_edit && focused != content_edit) {
					DoUndo();
					return;
				}
			}
			evt.Skip();
		});

		// 綁定事件
		cat_choice->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
			if (updating_ui) return;
			cur_cat = cat_choice->GetSelection();
			cur_item = (cur_cat >= 0 && !cats[cur_cat].items.empty()) ? 0 : -1;
			RefreshItemList();
		});

		btn_cat_add->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
			wxTextEntryDialog dlg(this, wxS("請輸入新分類名稱："), wxS("新增分類"));
			if (dlg.ShowModal() == wxID_OK) {
				std::string n = from_wx(dlg.GetValue().Trim(true).Trim(false));
				if (n.empty()) return;
				PushUndo();
				cats.push_back({ n, {} });
				cur_cat = static_cast<int>(cats.size()) - 1;
				cur_item = -1;
				RefreshCatChoice();
				RefreshItemList();
			}
		});

		btn_cat_ren->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
			if (cur_cat < 0) return;
			wxTextEntryDialog dlg(this, wxS("請輸入新的分類名稱："), wxS("重新命名分類"), to_wx(cats[cur_cat].name));
			if (dlg.ShowModal() == wxID_OK) {
				std::string n = from_wx(dlg.GetValue().Trim(true).Trim(false));
				if (n.empty()) return;
				PushUndo();
				cats[cur_cat].name = n;
				RefreshCatChoice();
			}
		});

		btn_cat_del->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
			if (cats.size() <= 1 || cur_cat < 0) {
				wxMessageBox(wxS("至少需要保留一個分類。"), wxS("提示"), wxOK | wxICON_INFORMATION, this);
				return;
			}
			if (wxMessageBox(wxS("確定要刪除此分類及其中的所有標籤嗎？"), wxS("刪除分類"), wxYES_NO | wxICON_WARNING, this) == wxYES) {
				PushUndo();
				cats.erase(cats.begin() + cur_cat);
				if (cur_cat >= static_cast<int>(cats.size()))
					cur_cat = static_cast<int>(cats.size()) - 1;
				cur_item = !cats[cur_cat].items.empty() ? 0 : -1;
				RefreshCatChoice();
				RefreshItemList();
			}
		});

		item_list->Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) {
			if (updating_ui) return;
			cur_item = item_list->GetSelection();
			RefreshEditors();
		});

		btn_add->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
			if (cur_cat < 0) return;
			PushUndo();
			cats[cur_cat].items.push_back({ "新標籤", "", TagSnippetType::Tag });
			cur_item = static_cast<int>(cats[cur_cat].items.size()) - 1;
			RefreshItemList();
			name_edit->SetFocus();
			name_edit->SelectAll();
		});

		btn_dup->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
			if (cur_cat < 0 || cur_item < 0) return;
			PushUndo();
			auto copy = cats[cur_cat].items[cur_item];
			copy.name += " - 複製";
			cats[cur_cat].items.insert(cats[cur_cat].items.begin() + cur_item + 1, copy);
			++cur_item;
			RefreshItemList();
		});

		btn_del->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
			if (cur_cat < 0 || cur_item < 0) return;
			PushUndo();
			cats[cur_cat].items.erase(cats[cur_cat].items.begin() + cur_item);
			if (cur_item >= static_cast<int>(cats[cur_cat].items.size()))
				cur_item = static_cast<int>(cats[cur_cat].items.size()) - 1;
			RefreshItemList();
		});

		btn_up->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
			if (cur_cat < 0 || cur_item <= 0) return;
			PushUndo();
			std::swap(cats[cur_cat].items[cur_item], cats[cur_cat].items[cur_item - 1]);
			--cur_item;
			RefreshItemList();
		});

		btn_dn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
			if (cur_cat < 0 || cur_item < 0 || cur_item + 1 >= static_cast<int>(cats[cur_cat].items.size())) return;
			PushUndo();
			std::swap(cats[cur_cat].items[cur_item], cats[cur_cat].items[cur_item + 1]);
			++cur_item;
			RefreshItemList();
		});

		name_edit->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
			if (updating_ui || cur_cat < 0 || cur_item < 0) return;
			std::string n = from_wx(name_edit->GetValue());
			cats[cur_cat].items[cur_item].name = n;
			item_list->SetString(cur_item, to_wx(n));
		});

		type_choice->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
			if (updating_ui || cur_cat < 0 || cur_item < 0) return;
			PushUndo();
			int sel = type_choice->GetSelection();
			if (sel < 0 || sel > 2) sel = 0;
			cats[cur_cat].items[cur_item].type = static_cast<TagSnippetType>(sel);
		});

		content_edit->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
			if (updating_ui || cur_cat < 0 || cur_item < 0) return;
			cats[cur_cat].items[cur_item].content = from_wx(content_edit->GetValue());
		});

		RefreshCatChoice();
		cur_item = (cur_cat >= 0 && !cats[cur_cat].items.empty()) ? 0 : -1;
		RefreshItemList();
	}

	std::vector<TagSnippetCategory> GetCategories() const { return cats; }
	int GetCurrentCategory() const { return cur_cat; }
};
}

std::string TagSnippetsPanel::GetStoragePath() const {
	wxFileName exe_fn(wxStandardPaths::Get().GetExecutablePath());
	wxString path = exe_fn.GetPath() + wxS("\\tag_presets.txt");
	return from_wx(path);
}

void TagSnippetsPanel::LoadPresets() {
	categories.clear();
	std::ifstream ifs(GetStoragePath(), std::ios::binary);
	if (ifs) {
		std::string line;
		TagSnippetCategory *cur = nullptr;
		while (std::getline(ifs, line)) {
			if (!line.empty() && line.back() == '\r') line.pop_back();
			if (line.size() >= 2 && line[0] == '[' && line.back() == ']') {
				std::string cat_name = unescape_str(line.substr(1, line.size() - 2));
				categories.push_back({ cat_name, {} });
				cur = &categories.back();
			}
			else if (cur && !line.empty()) {
				size_t tab1 = line.find('\t');
				if (tab1 != std::string::npos) {
					std::string name = unescape_str(line.substr(0, tab1));
					std::string rest = line.substr(tab1 + 1);
					size_t tab2 = rest.find('\t');
					if (tab2 != std::string::npos) {
						// 新格式：name \t type \t content
						int t = 0;
						try { t = std::stoi(rest.substr(0, tab2)); } catch (...) { t = 0; }
						if (t < 0 || t > 2) t = 0;
						std::string content = unescape_str(rest.substr(tab2 + 1));
						cur->items.push_back({ name, content, static_cast<TagSnippetType>(t) });
					}
					else {
						// 相容舊格式：name \t content
						cur->items.push_back({ name, unescape_str(rest), TagSnippetType::Tag });
					}
				}
			}
		}
	}

	if (categories.empty()) {
		TagSnippetCategory def_cat;
		def_cat.name = "預設分類";
		def_cat.items.push_back({ "淡入淡出", "{\\fad(200,200)}", TagSnippetType::Tag });
		def_cat.items.push_back({ "黃字紅邊", "{\\1c&H00FFFF&\\3c&H0000FF&}", TagSnippetType::Tag });
		def_cat.items.push_back({ "置頂居中", "{\\an8}", TagSnippetType::Tag });
		categories.push_back(std::move(def_cat));
	}

	std::string saved_cat = safe_get_opt_str("Tool/Tag Panel/Last Category", "");
	current_cat_index = 0;
	for (size_t i = 0; i < categories.size(); ++i) {
		if (categories[i].name == saved_cat) {
			current_cat_index = static_cast<int>(i);
			break;
		}
	}
}

void TagSnippetsPanel::SavePresets() const {
	std::ofstream ofs(GetStoragePath(), std::ios::binary | std::ios::trunc);
	if (!ofs) return;
	for (auto const& cat : categories) {
		ofs << "[" << escape_str(cat.name) << "]\n";
		for (auto const& it : cat.items) {
			ofs << escape_str(it.name) << "\t" << static_cast<int>(it.type) << "\t" << escape_str(it.content) << "\n";
		}
	}
}

void TagSnippetsPanel::RebuildCategoryChoice() {
	category_choice->Clear();
	for (auto const& cat : categories)
		category_choice->Append(to_wx(cat.name));
	if (current_cat_index >= 0 && current_cat_index < static_cast<int>(categories.size()))
		category_choice->SetSelection(current_cat_index);
}

void TagSnippetsPanel::RebuildTagButtons() {
	auto *sizer = scroll_win->GetSizer();
	sizer->Clear(true);
	if (current_cat_index >= 0 && current_cat_index < static_cast<int>(categories.size())) {
		for (auto const& it : categories[current_cat_index].items) {
			wxString prefix;
			if (it.type == TagSnippetType::Dialogue) prefix = wxS("[軸] ");
			else if (it.type == TagSnippetType::Copy) prefix = wxS("[複] ");

			auto *btn = new wxButton(scroll_win, wxID_ANY, prefix + to_wx(it.name), wxDefaultPosition, wxDefaultSize, wxBU_LEFT | wxBU_EXACTFIT);
			btn->SetToolTip(to_wx(it.content));
			TagSnippetItem item_copy = it;
			btn->Bind(wxEVT_BUTTON, [this, item_copy](wxCommandEvent&) {
				ApplyItem(item_copy);
			});
			sizer->Add(btn, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 4);
		}
	}
	scroll_win->FitInside();
	scroll_win->Layout();
	Layout();
}

void TagSnippetsPanel::ApplyItem(TagSnippetItem const& item) {
	switch (item.type) {
		case TagSnippetType::Tag:
			ApplyTagToSelectedLines(item.content);
			break;
		case TagSnippetType::Dialogue:
			InsertDialogueBlock(item.content);
			break;
		case TagSnippetType::Copy:
			CopyToClipboard(item.content);
			break;
	}
}

void TagSnippetsPanel::ApplyTagToSelectedLines(std::string const& tag_text) {
	if (tag_text.empty() || !context || !context->selectionController || !context->ass) return;
	auto const& sel = context->selectionController->GetSelectedSet();
	if (sel.empty()) return;

	for (AssDialogue *line : sel) {
		line->Text = tag_text + line->Text.get();
	}
	context->ass->Commit(wxS("套用常用標籤"), AssFile::COMMIT_DIAG_TEXT, -1, sel.size() == 1 ? *sel.begin() : nullptr);
}

void TagSnippetsPanel::InsertDialogueBlock(std::string const& raw_lines) {
	if (raw_lines.empty() || !context || !context->selectionController || !context->ass) return;
	AssDialogue *active = context->selectionController->GetActiveLine();
	if (!active) return;

	int base_start = active->Start;
	std::vector<std::unique_ptr<AssDialogue>> new_lines;

	std::istringstream iss(raw_lines);
	std::string line_str;
	while (std::getline(iss, line_str)) {
		if (!line_str.empty() && line_str.back() == '\r') line_str.pop_back();
		if (line_str.empty()) continue;
		try {
			new_lines.push_back(std::make_unique<AssDialogue>(line_str));
		}
		catch (...) {
			// 忽略無法解析的行
		}
	}
	if (new_lines.empty()) return;

	// 以第一行的開始時間為基準平移，對齊目前選取行的開始時間
	int offset = base_start - new_lines.front()->Start;
	auto insert_pos = std::next(context->ass->iterator_to(*active));
	Selection new_sel;
	AssDialogue *first_inserted = nullptr;

	for (auto &d : new_lines) {
		d->Start = d->Start + offset;
		d->End = d->End + offset;
		AssDialogue *ptr = d.release();
		context->ass->Events.insert(insert_pos, *ptr);
		new_sel.insert(ptr);
		if (!first_inserted) first_inserted = ptr;
	}

	context->ass->Commit(wxS("插入完整時間軸"), AssFile::COMMIT_DIAG_ADDREM);
	if (first_inserted)
		context->selectionController->SetSelectionAndActive(std::move(new_sel), first_inserted);
}

void TagSnippetsPanel::CopyToClipboard(std::string const& text) {
	if (text.empty()) return;
	SetClipboard(text);
	if (context && context->frame)
		context->frame->StatusTimeout(wxS("已複製到剪貼簿"), 2000);
}

void TagSnippetsPanel::OnCategoryChanged(wxCommandEvent&) {
	current_cat_index = category_choice->GetSelection();
	if (current_cat_index >= 0 && current_cat_index < static_cast<int>(categories.size()))
		safe_set_opt_str("Tool/Tag Panel/Last Category", categories[current_cat_index].name);
	RebuildTagButtons();
}

void TagSnippetsPanel::OnEditClicked(wxCommandEvent&) {
	TagSnippetsManagerDialog dlg(this, categories, current_cat_index);
	if (dlg.ShowModal() == wxID_OK) {
		categories = dlg.GetCategories();
		current_cat_index = dlg.GetCurrentCategory();
		if (current_cat_index < 0 || current_cat_index >= static_cast<int>(categories.size()))
			current_cat_index = 0;
		SavePresets();
		safe_set_opt_str("Tool/Tag Panel/Last Category", categories[current_cat_index].name);
		RebuildCategoryChoice();
		RebuildTagButtons();
	}
}

TagSnippetsPanel::TagSnippetsPanel(wxWindow *parent, agi::Context *c)
	: wxPanel(parent, wxID_ANY)
	, context(c)
{
	auto *main_sizer = new wxBoxSizer(wxVERTICAL);

	// 頂部：下拉清單 + 編輯按鈕（比照樣式選單的極簡風格）
	auto *top_bar = new wxBoxSizer(wxHORIZONTAL);
	category_choice = new wxChoice(this, wxID_ANY);
	edit_button = new wxButton(this, wxID_ANY, wxS("編輯"), wxDefaultPosition, wxSize(56, -1));
	top_bar->Add(category_choice, 1, wxEXPAND | wxRIGHT, 6);
	top_bar->Add(edit_button, 0);
	main_sizer->Add(top_bar, 0, wxEXPAND | wxALL, 6);

	// 下方：單欄垂直排列、可上下滾動的標籤按鈕區
	scroll_win = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL);
	scroll_win->SetScrollRate(0, 12);
	auto *list_sizer = new wxBoxSizer(wxVERTICAL);
	scroll_win->SetSizer(list_sizer);
	main_sizer->Add(scroll_win, 1, wxEXPAND | wxBOTTOM, 4);

	scroll_win->Bind(wxEVT_SIZE, [this](wxSizeEvent &evt) {
		scroll_win->FitInside();
		scroll_win->Layout();
		evt.Skip();
	});

	SetSizer(main_sizer);

	category_choice->Bind(wxEVT_CHOICE, &TagSnippetsPanel::OnCategoryChanged, this);
	edit_button->Bind(wxEVT_BUTTON, &TagSnippetsPanel::OnEditClicked, this);

	LoadPresets();
	RebuildCategoryChoice();
	RebuildTagButtons();
}
