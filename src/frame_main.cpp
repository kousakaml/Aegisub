// Copyright (c) 2005, Rodrigo Braz Monteiro, Niels Martin Hansen
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//
//   * Redistributions of source code must retain the above copyright notice,
//     this list of conditions and the following disclaimer.
//   * Redistributions in binary form must reproduce the above copyright notice,
//     this list of conditions and the following disclaimer in the documentation
//     and/or other materials provided with the distribution.
//   * Neither the name of the Aegisub Group nor the names of its contributors
//     may be used to endorse or promote products derived from this software
//     without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES,
// INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND
// FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE
// COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT,
// INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
// NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
// OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
// NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE,
// EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
//
// Aegisub Project http://www.aegisub.org/

/// @file frame_main.cpp
/// @brief Main window creation and control management
/// @ingroup main_ui

#include "frame_main.h"

#include "include/aegisub/context.h"
#include "include/aegisub/menu.h"
#include "include/aegisub/toolbar.h"
#include "include/aegisub/hotkey.h"

#include "ass_file.h"
#include "async_video_provider.h"
#include "audio_controller.h"
#include "audio_box.h"
#include "base_grid.h"
#include "compat.h"
#include "command/command.h"
#include "dialog_detached_video.h"
#include "dialog_manager.h"
#include "libresrc/libresrc.h"
#include "main.h"
#include "options.h"
#include "project.h"
#include "subs_controller.h"
#include "subs_edit_box.h"
#include "tag_snippets_panel.h"
#include "utils.h"
#include "version.h"
#include "video_box.h"
#include "video_controller.h"
#include "video_display.h"

#include <libaegisub/dispatch.h>
#include <libaegisub/log.h>

#include <cmath>

#include <wx/dnd.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/splitter.h>
#include <wx/statline.h>
#include <wx/sysopt.h>
#include <wx/toolbar.h>

#ifdef _WIN32
#include <imm.h>
#pragma comment(lib, "imm32.lib")

namespace {
	void DisableImeRecursively(wxWindow *win, wxWindow *keep_ime_root) {
		if (!win || win == keep_ime_root) return;
		if (HWND hwnd = static_cast<HWND>(win->GetHWND())) {
			ImmAssociateContext(hwnd, nullptr);
		}
		for (wxWindow *child : win->GetChildren()) {
			DisableImeRecursively(child, keep_ime_root);
		}
	}
}
#endif

namespace {
	void SyncMainSplitterToTop(wxWindow *frame, wxSizer *top_sizer, bool media_active) {
		auto *main_splitter = static_cast<wxSplitterWindow*>(wxWindow::FindWindowByName(wxS("MainVerticalSplitter"), frame));
		auto *top_panel = wxWindow::FindWindowByName(wxS("TopAreaPanel"), frame);
		auto *bottom_splitter = wxWindow::FindWindowByName(wxS("BottomAreaSplitter"), frame);
		if (!main_splitter || !top_panel || !bottom_splitter) return;

		if (media_active) {
			top_panel->InvalidateBestSize();
			top_sizer->Layout();
			int desired_h = top_sizer->GetMinSize().GetHeight();
			int max_h = main_splitter->GetClientSize().GetHeight() - frame->FromDIP(140);
			if (desired_h < frame->FromDIP(180)) desired_h = frame->FromDIP(180);
			if (max_h > frame->FromDIP(180) && desired_h > max_h) desired_h = max_h;

			main_splitter->SetSashInvisible(true);
			if (main_splitter->IsSplit()) {
				// 只有差距超過 2px 才更新，徹底杜絕重複觸發排版
				if (std::abs(main_splitter->GetSashPosition() - desired_h) > 2)
					main_splitter->SetSashPosition(desired_h);
			}
			else {
				main_splitter->SplitHorizontally(top_panel, bottom_splitter, desired_h);
			}
			main_splitter->Layout();
		}
		else {
			main_splitter->SetSashInvisible(false);
			int default_h = frame->FromDIP(240);
			if (!main_splitter->IsSplit()) {
				main_splitter->SplitHorizontally(top_panel, bottom_splitter, default_h);
			}
			else {
				// 回到無影片模式時，重設為舒適的預設編輯區高度
				main_splitter->SetSashPosition(default_h);
			}
			main_splitter->Layout();
			top_panel->Layout();
			// 強制觸發一次尺寸重算，解決關閉影片後必須手動拉視窗才恢復的問題
			frame->SendSizeEvent();
		}
	}
}

enum {
	ID_APP_TIMER_STATUSCLEAR = 12002
};

#ifdef WITH_STARTUPLOG
#define StartupLog(a) MessageBox(0, a, "Aegisub startup log", 0)
#else
#define StartupLog(a) LOG_I("frame_main/init") << a
#endif

/// Handle files drag and dropped onto Aegisub
class AegisubFileDropTarget final : public wxFileDropTarget {
	agi::Context *context;
public:
	AegisubFileDropTarget(agi::Context *context) : context(context) { }
	bool OnDropFiles(wxCoord, wxCoord, wxArrayString const& filenames) override {
		std::vector<agi::fs::path> files;
		for (wxString const& fn : filenames)
			files.push_back(from_wx(fn));
		agi::dispatch::Main().Async([=, this] { context->project->LoadList(files); });
		return true;
	}
};

FrameMain::FrameMain()
: wxFrame(nullptr, -1, "")
, context(std::make_unique<agi::Context>())
{
	StartupLog("Entering FrameMain constructor");

	SetSize(FromDIP(wxSize(920, 700)));

#ifdef __WXGTK__
	// XXX HACK XXX
	// We need to set LC_ALL to "" here for input methods to work reliably.
	setlocale(LC_ALL, "");

	// However LC_NUMERIC must be "C", otherwise some parsing fails.
	setlocale(LC_NUMERIC, "C");
#endif

	StartupLog("Initializing context controls");
	BindConnection(context->ass->AddCommitListener(&FrameMain::UpdateTitle, this));
	BindConnection(context->subsController->AddFileOpenListener(&FrameMain::OnSubtitlesOpen, this));
	BindConnection(context->subsController->AddFileSaveListener(&FrameMain::UpdateTitle, this));
	BindConnection(context->project->AddAudioProviderListener(&FrameMain::OnAudioOpen, this));
	BindConnection(context->project->AddVideoProviderListener(&FrameMain::OnVideoOpen, this));

	StartupLog("Initializing context frames");
	context->parent = this;
	context->frame = this;

	StartupLog("Apply saved Maximized state");
	if (OPT_GET("App/Maximized")->GetBool()) Maximize(true);

	StartupLog("Initialize toolbar");
	wxSystemOptions::SetOption("msw.remap", 0);
	BindConnection(OPT_SUB("App/Show Toolbar", &FrameMain::EnableToolBar, this));
	EnableToolBar(*OPT_GET("App/Show Toolbar"));

	StartupLog("Initialize menu bar");
	menu::GetMenuBar("main", this, (wxID_HIGHEST + 1) + 10000, context.get());

	StartupLog("Create status bar");
	CreateStatusBar(2);

	StartupLog("Set icon");
#ifdef _WIN32
	SetIcon(wxICON(wxicon));
#else
	wxIcon icon;
	icon.CopyFromBitmap(GETIMAGE(wxicon));
	SetIcon(icon);
#endif

	StartupLog("Create views and inner main window controls");
	InitContents();
	BindConnection(OPT_SUB("Video/Detached/Enabled", &FrameMain::OnVideoDetach, this));

	StartupLog("Set up drag/drop target");
	SetDropTarget(new AegisubFileDropTarget(context.get()));

	StartupLog("Load default file");
	context->project->CloseSubtitles();

	StartupLog("Display main window");
	AddFullScreenButton(this);
	Show();
	SetDisplayMode(1, 1);
	CallAfter([this] {
		if (!IsBeingDeleted()) {
			Layout();
			SyncMainSplitterToTop(this, TopSizer, showVideo || showAudio);
		}
	});

	StartupLog("Leaving FrameMain constructor");
}

FrameMain::~FrameMain () {
	context->project->CloseAudio();
	context->project->CloseVideo();

	DestroyChildren();
}

void FrameMain::EnableToolBar(agi::OptionValue const& opt) {
	if (opt.GetBool()) {
		if (!GetToolBar()) {
			toolbar::AttachToolbar(this, "main", context.get(), "Default");
			GetToolBar()->Realize();
		}
	}
	else if (wxToolBar *old_tb = GetToolBar()) {
		SetToolBar(nullptr);
		delete old_tb;
		Layout();
	}
}

void FrameMain::InitContents() {
	StartupLog("Create background panel");
	auto Panel = new wxPanel(this, -1, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxCLIP_CHILDREN);

	StartupLog("Create main vertical splitter (top edit area + bottom grid/tag area)");
	auto main_splitter = new wxSplitterWindow(Panel, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE | wxSP_3DSASH, wxS("MainVerticalSplitter"));
	main_splitter->SetMinimumPaneSize(FromDIP(120));
	main_splitter->SetSashGravity(0.0);

	// 有影片或音訊時禁止拖曳分隔線，改由視訊縮放自動控制高度
	main_splitter->Bind(wxEVT_SPLITTER_SASH_POS_CHANGING, [this](wxSplitterEvent &evt) {
		if (showVideo || showAudio) {
			evt.Veto();
			return;
		}
		evt.Skip();
	});

	auto top_panel = new wxPanel(main_splitter, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxCLIP_CHILDREN);
	top_panel->SetName(wxS("TopAreaPanel"));

	StartupLog("Create bottom splitter (grid + tag snippets panel)");
	auto bottom_splitter = new wxSplitterWindow(main_splitter, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE | wxSP_3DSASH, wxS("BottomAreaSplitter"));
	bottom_splitter->SetMinimumPaneSize(120);
	bottom_splitter->SetSashGravity(1.0); // 視窗縮放時保持右側標籤欄寬度不變

	StartupLog("Create subtitles grid");
	context->subsGrid = new BaseGrid(bottom_splitter, context.get());

	StartupLog("Create tag snippets panel");
	auto tagPanel = new TagSnippetsPanel(bottom_splitter, context.get());

	// 讀取記憶的寬度與開關狀態
	int saved_width = 280;
	bool show_tag_panel = true;
	try {
		saved_width = OPT_GET("Tool/Tag Panel/Width")->GetInt();
		show_tag_panel = OPT_GET("Tool/Tag Panel/Show")->GetBool();
	}
	catch (...) {}
	if (saved_width < 120) saved_width = 280;

	if (show_tag_panel) {
		bottom_splitter->SplitVertically(context->subsGrid, tagPanel, -saved_width);
	}
	else {
		bottom_splitter->Initialize(context->subsGrid);
		tagPanel->Hide();
	}

	// 拖曳分隔線時自動記住右側寬度
	bottom_splitter->Bind(wxEVT_SPLITTER_SASH_POS_CHANGED, [bottom_splitter](wxSplitterEvent &evt) {
		if (bottom_splitter->IsSplit()) {
			int total_w = bottom_splitter->GetClientSize().GetWidth();
			int right_w = total_w - evt.GetSashPosition();
			if (right_w >= 120) {
				try {
					OPT_SET("Tool/Tag Panel/Width")->SetInt(right_w);
				}
				catch (...) {}
			}
		}
		evt.Skip();
	});

	// 監聽頂部工具列按鈕切換顯示/隱藏
	BindConnection(OPT_SUB("Tool/Tag Panel/Show", [bottom_splitter, tagPanel, grid = context->subsGrid](agi::OptionValue const& opt) {
		bool show = opt.GetBool();
		if (show && !bottom_splitter->IsSplit()) {
			int w = 280;
			try {
				w = OPT_GET("Tool/Tag Panel/Width")->GetInt();
			}
			catch (...) {}
			if (w < 120) w = 280;
			tagPanel->Show();
			bottom_splitter->SplitVertically(grid, tagPanel, -w);
		}
		else if (!show && bottom_splitter->IsSplit()) {
			bottom_splitter->Unsplit(tagPanel);
			tagPanel->Hide();
		}
		bottom_splitter->Layout();
	}));

	StartupLog("Create video box");
	videoBox = new VideoBox(top_panel, false, context.get());

	StartupLog("Create audio box");
	context->audioBox = audioBox = new AudioBox(top_panel, context.get());

	StartupLog("Create subtitle editing box");
	auto EditBox = new SubsEditBox(top_panel, context.get());

#ifdef _WIN32
	DisableImeRecursively(this, EditBox);
#endif

	StartupLog("Arrange main sizers");
	ToolsSizer = new wxBoxSizer(wxVERTICAL);
	ToolsSizer->Add(audioBox, 0, wxEXPAND);
	ToolsSizer->Add(EditBox, 1, wxEXPAND);
	TopSizer = new wxBoxSizer(wxHORIZONTAL);
	TopSizer->Add(videoBox, 0, wxEXPAND, 0);
	TopSizer->Add(ToolsSizer, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 5);
	// 啟動時預設無影片且無音訊，先隱藏視訊與音訊區避免啟動排版錯位
	TopSizer->Show(videoBox, false, true);
	ToolsSizer->Show(audioBox, false, true);
	top_panel->SetSizer(TopSizer);
	top_panel->Layout();

	// 當視訊縮放倍率改變時，自動跟著調整上方區域高度（加入防重入與 2px 閾值，絕不卡死）
	if (videoBox) {
		videoBox->Bind(wxEVT_SIZE, [this](wxSizeEvent &evt) {
			static bool is_syncing = false;
			if (!is_syncing && (showVideo || showAudio)) {
				is_syncing = true;
				CallAfter([this] {
					if (!IsBeingDeleted() && (showVideo || showAudio))
						SyncMainSplitterToTop(this, TopSizer, true);
					is_syncing = false;
				});
			}
			evt.Skip();
		});
	}

	// 預設以無影片模式分割（上方編輯區可自由上下拖曳拉高）
	main_splitter->SplitHorizontally(top_panel, bottom_splitter, FromDIP(240));

	MainSizer = new wxBoxSizer(wxVERTICAL);
	MainSizer->Add(new wxStaticLine(Panel), 0, wxEXPAND, 0);
	MainSizer->Add(main_splitter, 1, wxEXPAND, 0);
	Panel->SetSizer(MainSizer);

	StartupLog("Perform layout");
	Layout();
	StartupLog("Leaving InitContents");
}

void FrameMain::SetDisplayMode(int video, int audio) {
	if (!IsShownOnScreen()) return;

	bool sv = false, sa = false;

	if (video == -1) sv = showVideo;
	else if (video)  sv = context->project->VideoProvider() && !context->dialog->Get<DialogDetachedVideo>();

	if (audio == -1) sa = showAudio;
	else if (audio)  sa = !!context->project->AudioProvider();

	// See if anything changed
	if (sv == showVideo && sa == showAudio) return;

	showVideo = sv;
	showAudio = sa;

	bool didFreeze = !IsFrozen();
	if (didFreeze) Freeze();

	context->videoController->Stop();

	TopSizer->Show(videoBox, showVideo, true);
	ToolsSizer->Show(audioBox, showAudio, true);

	CallAfter([this] {
		if (!IsBeingDeleted())
			SyncMainSplitterToTop(this, TopSizer, showVideo || showAudio);
	});

	MainSizer->Layout();
	Layout();

	if (didFreeze) Thaw();
}

void FrameMain::UpdateTitle() {
	wxString newTitle;
	if (context->subsController->IsModified()) newTitle << "* ";
	newTitle << context->subsController->Filename().filename().wstring();

#ifndef __WXMAC__
	newTitle << " - Aegisub " << GetAegisubLongVersionString();
#endif

#if defined(__WXMAC__)
	// On Mac, set the mark in the close button
	OSXSetModified(context->subsController->IsModified());
#endif

	if (GetTitle() != newTitle) SetTitle(newTitle);
}

void FrameMain::OnVideoOpen(AsyncVideoProvider *provider) {
	if (!provider) {
		SetDisplayMode(0, -1);
		return;
	}

	Freeze();
	int vidx = provider->GetWidth(), vidy = provider->GetHeight();

	// Set zoom level based on video resolution and window size
	double zoom = context->videoDisplay->GetWindowZoom();
	wxSize windowSize = GetSize();
	if (vidx*3*zoom > windowSize.GetX()*4 || vidy*4*zoom > windowSize.GetY()*6)
		context->videoDisplay->SetWindowZoom(zoom * .25);
	else if (vidx*3*zoom > windowSize.GetX()*2 || vidy*4*zoom > windowSize.GetY()*3)
		context->videoDisplay->SetWindowZoom(zoom * .5);

	SetDisplayMode(1,-1);

	if (OPT_GET("Video/Detached/Enabled")->GetBool() && !context->dialog->Get<DialogDetachedVideo>())
		cmd::call("video/detach", context.get());

	CallAfter([this] {
		if (!IsBeingDeleted() && (showVideo || showAudio))
			SyncMainSplitterToTop(this, TopSizer, true);
	});
	Thaw();
}

void FrameMain::OnVideoDetach(agi::OptionValue const& opt) {
	if (opt.GetBool())
		SetDisplayMode(0, -1);
	else if (context->project->VideoProvider())
		SetDisplayMode(1, -1);
}

void FrameMain::StatusTimeout(wxString text,int ms) {
	SetStatusText(text,1);
	StatusClear.SetOwner(this, ID_APP_TIMER_STATUSCLEAR);
	StatusClear.Start(ms,true);
}

BEGIN_EVENT_TABLE(FrameMain, wxFrame)
	EVT_TIMER(ID_APP_TIMER_STATUSCLEAR, FrameMain::OnStatusClear)
	EVT_CLOSE(FrameMain::OnCloseWindow)
	EVT_CHAR_HOOK(FrameMain::OnKeyDown)
	EVT_MOUSEWHEEL(FrameMain::OnMouseWheel)
END_EVENT_TABLE()

void FrameMain::OnCloseWindow(wxCloseEvent &event) {
	wxEventBlocker blocker(this, wxEVT_CLOSE_WINDOW);

	context->videoController->Stop();
	context->audioController->Stop();

	// Ask user if he wants to save first
	if (context->subsController->TryToClose(event.CanVeto()) == wxCANCEL) {
		event.Veto();
		return;
	}

	context->dialog.reset();

	// Store maximization state
	OPT_SET("App/Maximized")->SetBool(IsMaximized());

	Destroy();
}

void FrameMain::OnStatusClear(wxTimerEvent &) {
	SetStatusText("",1);
}

void FrameMain::OnAudioOpen(agi::AudioProvider *provider) {
	if (provider)
		SetDisplayMode(-1, 1);
	else
		SetDisplayMode(-1, 0);
}

void FrameMain::OnSubtitlesOpen() {
	UpdateTitle();
	SetDisplayMode(1, 1);
}

void FrameMain::OnKeyDown(wxKeyEvent &event) {
	hotkey::check("Main Frame", context.get(), event);
}

void FrameMain::OnMouseWheel(wxMouseEvent &evt) {
	ForwardMouseWheelEvent(this, evt);
}
