#pragma once

#include <string>
#include <vector>

#include <wx/panel.h>

namespace agi { struct Context; }

class wxButton;
class wxChoice;
class wxScrolledWindow;

enum class TagSnippetType {
	Tag = 0,       // 特效標籤（加在當前行開頭）
	Dialogue = 1,  // 完整時間軸（以當前行開始時間為基準平移並插入後方）
	Copy = 2       // 純複製（複製到剪貼簿）
};

struct TagSnippetItem {
	std::string name;
	std::string content;
	TagSnippetType type = TagSnippetType::Tag;
};

struct TagSnippetCategory {
	std::string name;
	std::vector<TagSnippetItem> items;
};

class TagSnippetsPanel final : public wxPanel {
	agi::Context *context;

	wxChoice *category_choice = nullptr;
	wxButton *edit_button = nullptr;
	wxScrolledWindow *scroll_win = nullptr;

	std::vector<TagSnippetCategory> categories;
	int current_cat_index = 0;

	std::string GetStoragePath() const;
	void LoadPresets();
	void SavePresets() const;

	void RebuildCategoryChoice();
	void RebuildTagButtons();
	void ApplyItem(TagSnippetItem const& item);
	void ApplyTagToSelectedLines(std::string const& tag_text);
	void InsertDialogueBlock(std::string const& raw_lines);
	void CopyToClipboard(std::string const& text);

	void OnCategoryChanged(wxCommandEvent&);
	void OnEditClicked(wxCommandEvent&);

public:
	TagSnippetsPanel(wxWindow *parent, agi::Context *c);
};
