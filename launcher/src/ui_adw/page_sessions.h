// TuxBlox - Linux Compatibility Layer for the Roblox Engine
// Copyright (C) 2026 TuxBlox Developers
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program. If not, see <https://www.gnu.org/licenses/>.

#pragma once
#include <memory>
#include <string>
#include <vector>

#include "app.h"
#include "log_entry.h"
#include "page.h"
#include "session_log_reader.h"
#include "sessions_page_state.h"

// third Parties
#include <adwaita.h>

namespace tuxblox {

class SessionsPage : public Page {
public:
    explicit SessionsPage(App &app);
    GtkWidget *widget() const override;
    void update(const AppSnapshot &snap) override;

private:
    struct Toggle {
        GtkWidget *pButton = nullptr;
        bool on = false;
    };

    // away is the reader's doing, never the view measuring lines
    struct TailFollow {
        GtkWidget *pScroll = nullptr;
        GtkTextView *pView = nullptr;
        bool enabled = true;
        bool away = false;
        bool readerMoved = false;
    };

    static void connectTailFollow(TailFollow &follow, GtkWidget *pScroll, GtkTextView *pView);
    static void pinToTail(const TailFollow &follow);
    static void onTailRangeChanged(GtkAdjustment *pPosition, gpointer data);
    static void onTailPositionChanged(GtkAdjustment *pPosition, gpointer data);
    static gboolean onTailScrolled(GtkEventControllerScroll *pController, double dx, double dy, gpointer data);
    static void onTailScrollbarPressed(GtkGestureClick *pGesture, int presses, double x, double y,
                                       gpointer data);

    GtkWidget *buildList();
    GtkWidget *buildLogPane();
    GtkWidget *buildDetailHeader();
    GtkWidget *buildStatCards();
    GtkWidget *buildMemoryCard();
    GtkWidget *buildActions();
    void sendSessionReport(const Session &session);
    static void onReportClicked(GtkButton *pButton, gpointer data);
    GtkWidget *buildFindBar();
    GtkWidget *toggleButton(Toggle &toggle, const char *pLabel, bool on);
    GtkWidget *buildFilterButton();
    GtkWidget *filterCheck(const char *pLabel, bool &flag);

    struct RenderedRow {
        int pid = 0;
        bool running = false;
        bool crashed = false;
    };
    static std::vector<RenderedRow> shapeOf(const SessionsView &view);

    void rebuildList(const SessionsView &view);
    void updateMetaInPlace(const SessionsView &view);
    void selectSession(int pid);
    void highlightSelectedRow();
    void reconcileReader(const AppSnapshot &snap);
    void showEntries();
    void appendEntry(const LogEntry &entry);
    void applyFilter();
    void applyFind();
    void highlightVisibleMatches();
    void showMatchCount();
    void stepToMatch(int step);
    void scrollToTail();
    void refreshHeader(const AppSnapshot &snap);

    static void onRowActivated(GtkListBox *pList, GtkListBoxRow *pRow, gpointer data);
    static void onToggle(GtkButton *pButton, gpointer data);
    static void onFilterToggled(GtkCheckButton *pCheck, gpointer data);
    static void onRowStopClicked(GtkButton *pButton, gpointer data);
    static void onCopyClicked(GtkButton *pButton, gpointer data);
    static void onSaveClicked(GtkButton *pButton, gpointer data);
    static void onSaveChosen(GObject *pSource, GAsyncResult *pResult, gpointer data);
    static void onPopOutClicked(GtkButton *pButton, gpointer data);
    static void onFolderClicked(GtkButton *pButton, gpointer data);
    static void onFindChanged(GtkEditable *pEditable, gpointer data);
    static void onFindStep(GtkButton *pButton, gpointer data);
    static void onJumpToEnd(GtkButton *pButton, gpointer data);
    static void onLogPositionChanged(GtkAdjustment *pPosition, gpointer data);
    static void onLogClick(GtkGestureClick *pGesture, int presses, double x, double y, gpointer data);

    App &app_;
    GtkWidget *pRoot_ = nullptr;

    GtkWidget *pListBox_ = nullptr;
    GtkWidget *pEmpty_ = nullptr;
    std::vector<GtkWidget *> rows_;
    std::vector<RenderedRow> renderedShape_;
    std::vector<GtkLabel *> renderedMetas_;
    std::string renderedEmpty_;

    GtkLabel *pName_ = nullptr;
    GtkLabel *pStatUptime_ = nullptr;
    GtkLabel *pStatMemory_ = nullptr;
    GtkLabel *pStatCpu_ = nullptr;
    GtkLabel *pPeak_ = nullptr;
    GtkWidget *pChart_ = nullptr;
    std::vector<double> chartSamples_;
    static void drawChart(GtkDrawingArea *pArea, cairo_t *pCairo, int width, int height, gpointer data);
    GtkWidget *pActions_ = nullptr;
    GtkWidget *pFindBar_ = nullptr;
    GtkLabel *pState_ = nullptr;
    GtkLabel *pMeta_ = nullptr;
    GtkLabel *pSources_ = nullptr;
    GtkWidget *pJumpToEnd_ = nullptr;

    struct PopOut {
        int pid = 0;
        GtkWindow *pWindow = nullptr;
        GtkTextBuffer *pBuffer = nullptr;
        GtkTextView *pView = nullptr;
        GtkWidget *pFindBar = nullptr;
        GtkWidget *pFindEntry = nullptr;
        TailFollow follow;
        std::unique_ptr<SessionLogReader> pReader;
    };
    std::vector<std::unique_ptr<PopOut>> popOuts_;
    void pumpPopOuts();
    static void onPopOutClosed(GtkWindow *pWindow, gpointer data);
    static void findInPopOut(PopOut &out);
    static void stepPopOutFind(PopOut &out, int step);
    static void onPopOutPositionChanged(GtkAdjustment *pPosition, gpointer data);
    static void onPopOutFindChanged(GtkEditable *pEditable, gpointer data);
    static void onPopOutFindStep(GtkButton *pButton, gpointer data);
    static void onPopOutFindClose(GtkButton *pButton, gpointer data);
    static gboolean onPopOutKeyPressed(GtkEventControllerKey *pController, guint keyval, guint keycode,
                                       GdkModifierType state, gpointer data);

    GtkTextView *pLog_ = nullptr;
    GtkTextBuffer *pBuffer_ = nullptr;
    GtkWidget *pLogScroll_ = nullptr;
    GtkWidget *pFind_ = nullptr;
    GtkLabel *pFindCount_ = nullptr;

    Toggle follow_;
    Toggle wrap_;
    Toggle tidy_;
    LogFilter filter_;

    std::unique_ptr<SessionLogReader> pReader_;
    std::string readerCaptured_;
    std::string readerRoblox_;
    std::vector<LogEntry> entries_;
    int selectedPid_ = 0;
    TailFollow logFollow_;
    bool replacingText_ = false;
    std::string renderedQuery_;
    size_t currentMatch_ = 0;
    size_t matchCount_ = 0;
};

} // namespace tuxblox
