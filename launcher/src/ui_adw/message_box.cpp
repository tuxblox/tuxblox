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

#include "message_box.h"
#include "adw_env.h"
#include "adw_look.h"
#include "dialog.h"
#include "i18n.h"
#include "install_paths.h"
#include "ui_stack.h"
#include "widgets.h"

#include <cerrno>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include <unistd.h>

// third Parties
#include <gdk/x11/gdkx.h>
#include <X11/Xatom.h>

// third Parties
#include <adwaita.h>

namespace tuxblox {

namespace {

void onClosed(AdwDialog *, gpointer data) {
    g_main_loop_quit(static_cast<GMainLoop *>(data));
}

bool startInterface(bool *pStarted) {
    static bool noDisplay = false;
    i18n::ensureInitialized();

    *pStarted = false;
    if (noDisplay) return false;
    if (gtk_is_initialized()) return true;

    useBundledEnvironment(interfaceStackRoot());
    if (!gtk_init_check()) {
        restoreBundledEnvironment();
        noDisplay = true;
        return false;
    }
    adw_init();
    applyLook();
    applyLauncherTheme("system");
    *pStarted = true;
    return true;
}

GdkTexture *readIconFd(int fd) {
    if (fd < 0) return nullptr;

    std::string contents;
    char buffer[8192];
    for (;;) {
        const ssize_t got = read(fd, buffer, sizeof(buffer));
        if (got > 0) contents.append(buffer, static_cast<size_t>(got));
        else if (got == 0 || errno != EINTR) break;
        if (contents.size() > 4u * 1024 * 1024) { contents.clear(); break; }
    }
    close(fd);

    const gsize length = contents.size();
    const auto *pBytes = reinterpret_cast<const guchar *>(contents.data());
    const auto read32 = [pBytes](int at) {
        return static_cast<gsize>(pBytes[at]) | static_cast<gsize>(pBytes[at + 1]) << 8 |
               static_cast<gsize>(pBytes[at + 2]) << 16 | static_cast<gsize>(pBytes[at + 3]) << 24;
    };

    GdkTexture *pTexture = nullptr;
    if (length > 8) {
        const gsize width = read32(0);
        const gsize height = read32(4);
        if (width > 0 && height > 0 && width <= 512 && height <= 512 && length - 8 >= width * height * 4) {
            GBytes *pRows = g_bytes_new(contents.data() + 8, width * height * 4);
            pTexture = gdk_memory_texture_new(static_cast<int>(width), static_cast<int>(height),
                                              GDK_MEMORY_R8G8B8A8, pRows, width * 4);
            g_bytes_unref(pRows);
        }
    }
    return pTexture;
}

int ignoreXError(Display *, XErrorEvent *) { return 0; }

Window findParentAppWindow(Display *pDisplay) {
    const unsigned long parent = static_cast<unsigned long>(getppid());
    Atom clientList = XInternAtom(pDisplay, "_NET_CLIENT_LIST_STACKING", True);
    const Atom pidProperty = XInternAtom(pDisplay, "_NET_WM_PID", True);
    const bool stacked = clientList != None;

    if (!stacked) clientList = XInternAtom(pDisplay, "_NET_CLIENT_LIST", True);
    if (clientList == None || pidProperty == None) return None;

    Atom type = None;
    int format = 0;
    unsigned long count = 0;
    unsigned long remaining = 0;
    unsigned char *pBytes = nullptr;
    if (XGetWindowProperty(pDisplay, DefaultRootWindow(pDisplay), clientList, 0, 4096, False,
                           XA_WINDOW, &type, &format, &count, &remaining, &pBytes) != Success) {
        return None;
    }

    Window found = None;
    const Window *pWindows = reinterpret_cast<const Window *>(pBytes);
    for (unsigned long at = 0; pWindows != nullptr && at < count && (stacked || found == None); ++at) {
        unsigned char *pPid = nullptr;
        unsigned long pidCount = 0;
        if (XGetWindowProperty(pDisplay, pWindows[at], pidProperty, 0, 1, False, XA_CARDINAL, &type,
                               &format, &pidCount, &remaining, &pPid) != Success) {
            continue;
        }
        if (pPid != nullptr && pidCount == 1 && *reinterpret_cast<unsigned long *>(pPid) == parent) {
            found = pWindows[at];
        }
        if (pPid != nullptr) XFree(pPid);
    }
    if (pBytes != nullptr) XFree(pBytes);
    return found;
}

Window parentAppWindowForBox() {
    Display *pDisplay = XOpenDisplay(nullptr);
    if (pDisplay == nullptr) return None;

    XErrorHandler previous = XSetErrorHandler(ignoreXError);
    const Window parent = findParentAppWindow(pDisplay);
    XSync(pDisplay, False);
    XSetErrorHandler(previous);
    XCloseDisplay(pDisplay);

    setenv("GDK_BACKEND", "x11", 1);
    return parent;
}

void markAsDialogOf(AdwDialog *pDialog, Window parent) {
    if (parent == None) return;

    GtkRoot *pRoot = gtk_widget_get_root(GTK_WIDGET(pDialog));
    GdkSurface *pSurface = GTK_IS_NATIVE(pRoot) ? gtk_native_get_surface(GTK_NATIVE(pRoot)) : nullptr;
    if (pSurface == nullptr || !GDK_IS_X11_SURFACE(pSurface)) return;

    Display *pDisplay = GDK_SURFACE_XDISPLAY(pSurface);
    const Window box = GDK_SURFACE_XID(pSurface);

    XSetTransientForHint(pDisplay, box, parent);

    const Atom state = XInternAtom(pDisplay, "_NET_WM_STATE", False);
    const Atom modal = XInternAtom(pDisplay, "_NET_WM_STATE_MODAL", False);
    if (state != None && modal != None) {
        XEvent ask = {};

        XChangeProperty(pDisplay, box, state, XA_ATOM, 32, PropModeAppend,
                        reinterpret_cast<const unsigned char *>(&modal), 1);

        ask.xclient.type = ClientMessage;
        ask.xclient.window = box;
        ask.xclient.message_type = state;
        ask.xclient.format = 32;
        ask.xclient.data.l[0] = 1; // _NET_WM_STATE_ADD
        ask.xclient.data.l[1] = static_cast<long>(modal);
        ask.xclient.data.l[3] = 1; // asked for by the program itself, not by a pager
        XSendEvent(pDisplay, DefaultRootWindow(pDisplay), False,
                   SubstructureNotifyMask | SubstructureRedirectMask, &ask);
    }

    if (GTK_IS_WINDOW(pRoot)) gtk_window_present(GTK_WINDOW(pRoot));
}

void runDialog(AdwDialog *pDialog, GdkTexture *pIcon, Window parent = None) {
    GMainLoop *pLoop = g_main_loop_new(nullptr, FALSE);

    g_signal_connect(pDialog, "closed", G_CALLBACK(onClosed), pLoop);
    adw_dialog_present(pDialog, nullptr);

    markAsDialogOf(pDialog, parent);

    if (pIcon != nullptr) {
        GtkRoot *pRoot = gtk_widget_get_root(GTK_WIDGET(pDialog));
        GdkSurface *pSurface = GTK_IS_NATIVE(pRoot) ? gtk_native_get_surface(GTK_NATIVE(pRoot)) : nullptr;
        if (pSurface != nullptr && GDK_IS_TOPLEVEL(pSurface)) {
            GList *pOne = g_list_append(nullptr, pIcon);
            gdk_toplevel_set_icon_list(GDK_TOPLEVEL(pSurface), pOne);
            g_list_free(pOne);
        }
    }

    g_main_loop_run(pLoop);
    g_main_loop_unref(pLoop);
}

} // namespace

void showChangelogsBox(const std::string &version, const std::string &markdown) {
    bool startedGtk = false;
    if (!startInterface(&startedGtk)) return;

    runDialog(buildChangelogsDialog(i18n::tr("What's new"), version, markdown), nullptr);

    if (startedGtk) restoreBundledEnvironment();
}

bool showErrorMessageBoxWithAction(const std::string &title, const std::string &message, const std::string &actionLabel) {
    bool startedGtk = false;
    if (!startInterface(&startedGtk)) {
        fprintf(stderr, "TuxBlox: %s\n%s\n", title.c_str(), message.c_str());
        return false;
    }

    bool actionChosen = false;
    std::vector<DialogButton> buttons;
    buttons.push_back({i18n::tr("OK"), nullptr, nullptr, false});
    if (!actionLabel.empty()) {
        buttons.push_back({actionLabel, "suggested-action", [&actionChosen] { actionChosen = true; }, false});
    }

    runDialog(buildDialog(title, message, std::move(buttons)), nullptr);

    if (startedGtk) restoreBundledEnvironment();
    return actionChosen;
}

void showErrorMessageBox(const std::string &title, const std::string &message) {
    showErrorMessageBoxWithAction(title, message, "");
}

void showErrorMessageBoxWithCopy(const std::string &title, const std::string &message, const std::string &copyText) {
    bool startedGtk = false;
    if (!startInterface(&startedGtk)) {
        fprintf(stderr, "TuxBlox: %s\n%s\n", title.c_str(), message.c_str());
        return;
    }

    std::vector<DialogButton> buttons;
    if (!copyText.empty()) {
        buttons.push_back({i18n::tr("Copy"), nullptr,
                           [copyText] {
                               GdkDisplay *pDisplay = gdk_display_get_default();
                               if (pDisplay != nullptr) gdk_clipboard_set_text(gdk_display_get_clipboard(pDisplay), copyText.c_str());
                           },
                           false});
    }
    buttons.push_back({i18n::tr("OK"), nullptr, nullptr, false});

    runDialog(buildDialog(title, message, std::move(buttons)), nullptr);

    if (startedGtk) restoreBundledEnvironment();
}

MessageBoxOutcome showRequestedMessageBox(const std::string &title, const std::string &message,
                                          const std::string &buttons, int defaultButton, bool canDismiss,
                                          int iconFd) {
    MessageBoxOutcome outcome;

    const Window parent = parentAppWindowForBox();

    bool startedGtk = false;
    if (!startInterface(&startedGtk)) return outcome;

    std::vector<std::string> labels;
    for (size_t at = 0; at <= buttons.size();) {
        const size_t comma = buttons.find(',', at);
        const size_t end = comma == std::string::npos ? buttons.size() : comma;
        if (end > at) labels.push_back(buttons.substr(at, end - at));
        if (comma == std::string::npos) break;
        at = comma + 1;
    }
    if (labels.empty()) labels.push_back(i18n::tr("OK"));

    std::vector<DialogButton> made;
    for (size_t at = 0; at < labels.size(); ++at) {
        const bool last = at + 1 == labels.size();
        const int which = static_cast<int>(at);
        made.push_back({labels[at], last ? "suggested-action" : nullptr,
                        [&outcome, which] {
                            outcome.how = MessageBoxOutcome::Pressed;
                            outcome.button = which;
                        },
                        defaultButton < 0 ? last : which == defaultButton});
    }

    GdkTexture *pIcon = readIconFd(iconFd);
    outcome.how = MessageBoxOutcome::Dismissed;
    AdwDialog *pDialog = buildDialog(title, message, std::move(made));
    adw_dialog_set_can_close(pDialog, canDismiss);
    runDialog(pDialog, pIcon, parent);
    if (pIcon != nullptr) g_object_unref(pIcon);

    if (startedGtk) restoreBundledEnvironment();
    return outcome;
}

} // namespace tuxblox
