#include "tag_snippets_panel.h"

#include "ass_dialogue.h"
#include "ass_file.h"
#include "compat.h"
#include "include/aegisub/context.h"
#include "options.h"
#include "selection_controller.h"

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
		content_edit->Enable(has_item);
		if (has_item) {
			name_edit->ChangeValue(to_wx(cats[cur_cat].items[cur_item].name));
			content_edit->ChangeValue(to_wx(cats[cur_cat].items[cur_item].content));
		}
		else {
			name_edit->ChangeValue("");
			content_edit->ChangeValue("");
		}
		updating_ui = false;
	}

public:
	TagSnippetsManagerDialog(wxWindow *parent, std::vector<TagSnippetCategory> initial_cats, int initial_cat)
		: wxDialog(parent, wxID_ANY, wxS("標籤管理器"), wxDefaultPosition, wxSize(640, 440), wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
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
		item_list = new wxListBox(item_box, wxID_ANY, wxDefaultPosition, wxSize(200, 220));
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
		right_col->Add(name_edit, 0, wxEXPAND | wxBOTTOM, 10);

		right_col->Add(new wxStaticText(item_box, wxID_ANY, wxS("標籤內容 (ASS Tag)：")), 0, wxBOTTOM, 4);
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
			cats[cur_cat].items.push_back({ "新標籤", "" });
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
				size_t tab = line.find('\t');
				if (tab != std::string::npos) {
					std::string name = unescape_str(line.substr(0, tab));
					std::string content = unescape_str(line.substr(tab + 1));
					cur->items.push_back({ name, content });
				}
			}
		}
	}

	if (categories.empty()) {
		TagSnippetCategory def_cat;
		def_cat.name = "預設分類";
		def_cat.items.push_back({ "淡入淡出", "{\\fad(200,200)}" });
		def_cat.items.push_back({ "黃字紅邊", "{\\1c&H00FFFF&\\3c&H0000FF&}" });
		def_cat.items.push_back({ "置頂居中", "{\\an8}" });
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
			ofs << escape_str(it.name) << "\t" << escape_str(it.content) << "\n";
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
			auto *btn = new wxButton(scroll_win, wxID_ANY, to_wx(it.name), wxDefaultPosition, wxDefaultSize, wxBU_LEFT | wxBU_EXACTFIT);
			btn->SetToolTip(to_wx(it.content));
			std::string tag_content = it.content;
			btn->Bind(wxEVT_BUTTON, [this, tag_content](wxCommandEvent&) {
				ApplyTagToSelectedLines(tag_content);
			});
			sizer->Add(btn, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 4);
		}
	}
	scroll_win->FitInside();
	scroll_win->Layout();
	Layout();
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
