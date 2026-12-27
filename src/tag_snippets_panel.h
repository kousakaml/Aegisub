#pragma once

#include <string>
#include <vector>

#include <wx/panel.h>

namespace agi { struct Context; }

class wxButton;
class wxChoice;
class wxScrolledWindow;
class wxWrapSizer;

struct TagSnippetItem {
	std::string name;
	std::string content;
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
	wxWrapSizer *buttons_sizer = nullptr;

	std::vector<TagSnippetCategory> categories;
	int current_cat_index = 0;

	std::string GetStoragePath() const;
	void LoadPresets();
	void SavePresets() const;

	void RebuildCategoryChoice();
	void RebuildTagButtons();
	void ApplyTagToSelectedLines(std::string const& tag_text);

	void OnCategoryChanged(wxCommandEvent&);
	void OnEditClicked(wxCommandEvent&);

public:
	TagSnippetsPanel(wxWindow *parent, agi::Context *c);
};
