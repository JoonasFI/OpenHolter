"""macOS side of the desktop app, written directly with AppKit and WebKit (PyObjC).

- A menu bar item that is always there while the app runs: state, open, start at login, quit.
- An app window that shows the web interface in WebKit (the engine of Safari), without an address
  bar or tabs. Closing the window does not stop anything: recording and looking for the strap go on
  in the menu bar. The Dock icon shows only while the window is open.
- Every change to AppKit happens on the main thread; a timer polls the service thread.
"""
from __future__ import annotations

import io
import time
import webbrowser
from pathlib import Path
from typing import Any, Optional
from urllib.parse import urlparse

import AppKit
import Foundation
import objc
import WebKit

from . import __version__
from .desktop import (PROJECT_URL, Service, icon_image, log, login_item_enabled, open_folder,
                      set_login_item, state_text, t, url)

ON, OFF = AppKit.NSControlStateValueOn, AppKit.NSControlStateValueOff
ZOOM_KEY = "OpenHolterPageZoom"
ASKED_LOGIN_KEY = "OpenHolterAskedStartAtLogin"


def _nsimage(pil: Any, size: float) -> Any:
    buf = io.BytesIO()
    pil.save(buf, "png")
    data = buf.getvalue()
    img = AppKit.NSImage.alloc().initWithData_(Foundation.NSData.dataWithBytes_length_(data, len(data)))
    img.setSize_((size, size))
    return img


def _unique(folder: Path, name: str) -> Path:
    name = Path(name).name or "openholter"
    p = folder / name
    stem, suffix, n = p.stem, p.suffix, 2
    while p.exists():
        p = folder / f"{stem} ({n}){suffix}"
        n += 1
    return p


def _alert(title: str, text: str, buttons: list, style: int = AppKit.NSAlertStyleInformational) -> int:
    """A modal dialog; returns the index of the pressed button."""
    a = AppKit.NSAlert.alloc().init()
    a.setMessageText_(title)
    a.setInformativeText_(text)
    a.setAlertStyle_(style)
    for b in buttons:
        a.addButtonWithTitle_(b)
    AppKit.NSApp.activateIgnoringOtherApps_(True)
    return int(a.runModal()) - AppKit.NSAlertFirstButtonReturn


class Controller(AppKit.NSObject, protocols=[objc.protocolNamed("WKNavigationDelegate"),
                                                objc.protocolNamed("WKUIDelegate"),
                                                objc.protocolNamed("WKDownloadDelegate"),
                                                objc.protocolNamed("NSWindowDelegate"),
                                                objc.protocolNamed("NSApplicationDelegate")]):
    """Menu bar item, app window, app menus and the web view's delegates."""

    def initWithService_cfg_openWindow_(self, service: Service, cfg: Any, open_window: bool) -> Any:
        self = objc.super(Controller, self).init()
        if self is None:
            return None
        self.service, self.cfg = service, cfg
        self.pending_open, self.started, self.last = open_window, time.monotonic(), None
        self.window: Any = None
        self.web: Any = None
        self.downloads: dict = {}
        self.quitting = False
        return self

    # ------------------------------------------------------------------ setup

    @objc.python_method
    def setUp(self) -> None:
        item = AppKit.NSStatusBar.systemStatusBar().statusItemWithLength_(AppKit.NSVariableStatusItemLength)
        image = _nsimage(icon_image(True), 18)
        image.setTemplate_(True)  # the menu bar colours it for light and dark mode
        item.button().setImage_(image)
        item.button().setToolTip_("OpenHolter")
        self.item = item

        menu = AppKit.NSMenu.alloc().init()
        menu.setAutoenablesItems_(False)
        add = lambda title, action: self._add(menu, title, action)
        add(t("Avaa OpenHolter", "Open OpenHolter"), "showWindow:")
        add(t("Avaa selaimessa", "Open in the browser"), "openInBrowser:")
        self.state_item = add(state_text(None), None)
        menu.addItem_(AppKit.NSMenuItem.separatorItem())
        self.login_item = add(t("Käynnistä kirjautuessa", "Start at login"), "toggleLogin:")
        self.login_item.setState_(ON if login_item_enabled() else OFF)
        add(t("Näytä tallenteiden kansio", "Show the recordings folder"), "showData:")
        add(t("Näytä loki", "Show the log"), "showLog:")
        menu.addItem_(AppKit.NSMenuItem.separatorItem())
        add(f"OpenHolter {__version__}", None)
        add(t("Lisätietoja…", "More information…"), "moreInfo:")
        menu.addItem_(AppKit.NSMenuItem.separatorItem())
        add(t("Lopeta", "Quit"), "terminate:")
        item.setMenu_(menu)

        AppKit.NSApp.setMainMenu_(self._main_menu())
        self.timer = Foundation.NSTimer.scheduledTimerWithTimeInterval_target_selector_userInfo_repeats_(
            1.0, self, "tick:", None, True)

    @objc.python_method
    def _add(self, menu: Any, title: str, action: Optional[str], key: str = "", mods: Optional[int] = None,
             target: Any = "self") -> Any:
        mi = AppKit.NSMenuItem.alloc().initWithTitle_action_keyEquivalent_(title, action, key)
        if mods is not None:
            mi.setKeyEquivalentModifierMask_(mods)
        if action is None:
            mi.setEnabled_(False)
        elif target == "self":
            mi.setTarget_(self)
        menu.addItem_(mi)
        return mi

    @objc.python_method
    def _main_menu(self) -> Any:
        """The menus at the top of the screen while the window is open."""
        cmd = AppKit.NSEventModifierFlagCommand
        bar = AppKit.NSMenu.alloc().init()

        def submenu(title: str) -> Any:
            top = AppKit.NSMenuItem.alloc().init()
            m = AppKit.NSMenu.alloc().initWithTitle_(title)
            top.setSubmenu_(m)
            bar.addItem_(top)
            return m

        m = submenu("OpenHolter")
        self._add(m, t("Lisätietoja OpenHolterista", "About OpenHolter"), "moreInfo:")
        m.addItem_(AppKit.NSMenuItem.separatorItem())
        self._add(m, t("Kätke OpenHolter", "Hide OpenHolter"), "hide:", "h", target=None)
        m.addItem_(AppKit.NSMenuItem.separatorItem())
        self._add(m, t("Lopeta OpenHolter", "Quit OpenHolter"), "terminate:", "q", target=None)

        m = submenu(t("Muokkaa", "Edit"))
        self._add(m, t("Kumoa", "Undo"), "undo:", "z", target=None)
        self._add(m, t("Tee uudelleen", "Redo"), "redo:", "Z", target=None)
        m.addItem_(AppKit.NSMenuItem.separatorItem())
        self._add(m, t("Leikkaa", "Cut"), "cut:", "x", target=None)
        self._add(m, t("Kopioi", "Copy"), "copy:", "c", target=None)
        self._add(m, t("Sijoita", "Paste"), "paste:", "v", target=None)
        self._add(m, t("Valitse kaikki", "Select All"), "selectAll:", "a", target=None)

        m = submenu(t("Näytä", "View"))
        self._add(m, t("Lataa uudelleen", "Reload"), "reloadPage:", "r")
        m.addItem_(AppKit.NSMenuItem.separatorItem())
        self._add(m, t("Todellinen koko", "Actual Size"), "zoomReset:", "0")
        self._add(m, t("Suurenna", "Zoom In"), "zoomIn:", "+")
        self._add(m, t("Pienennä", "Zoom Out"), "zoomOut:", "-")
        m.addItem_(AppKit.NSMenuItem.separatorItem())
        self._add(m, t("Koko näyttö", "Full Screen"), "toggleFullScreen:", "f",
                  cmd | AppKit.NSEventModifierFlagControl, target=None)

        m = submenu(t("Ikkuna", "Window"))
        self._add(m, t("Pienennä Dockiin", "Minimise"), "performMiniaturize:", "m", target=None)
        self._add(m, t("Sulje ikkuna", "Close Window"), "performClose:", "w", target=None)
        self._add(m, t("Avaa selaimessa", "Open in the Browser"), "openInBrowser:")
        return bar

    # ------------------------------------------------------------------ menu bar actions

    def showWindow_(self, _sender: Any) -> None:
        AppKit.NSApp.setActivationPolicy_(AppKit.NSApplicationActivationPolicyRegular)
        if self.window is None:
            self._make_window()
        self.window.makeKeyAndOrderFront_(None)
        AppKit.NSApp.activateIgnoringOtherApps_(True)

    @objc.python_method
    def askStartAtLogin(self) -> None:
        """Once, on the first start: automatic recording works only while the app runs."""
        defaults = Foundation.NSUserDefaults.standardUserDefaults()
        if defaults.boolForKey_(ASKED_LOGIN_KEY) or login_item_enabled():
            return
        defaults.setBool_forKey_(True, ASKED_LOGIN_KEY)
        pressed = _alert(t("Käynnistetäänkö OpenHolter kirjautuessa?", "Start OpenHolter when you log in?"),
                         t("Automaattinen tallennus toimii vain, kun OpenHolter on käynnissä. Valinnan voi muuttaa "
                           "milloin tahansa valikkorivin OpenHolter-valikosta.",
                           "Automatic recording works only while OpenHolter is running. You can change this at any "
                           "time from the OpenHolter menu in the menu bar."),
                         [t("Käynnistä kirjautuessa", "Start at Login"), t("Ei nyt", "Not Now")])
        if pressed == 0:
            try:
                set_login_item(True)
            except Exception:
                log.exception("start at login")
            self.login_item.setState_(ON if login_item_enabled() else OFF)

    def openInBrowser_(self, _sender: Any) -> None:
        webbrowser.open(url(self.cfg))

    def toggleLogin_(self, sender: Any) -> None:
        try:
            set_login_item(not login_item_enabled())
        except Exception:
            log.exception("start at login")
        self.login_item.setState_(ON if login_item_enabled() else OFF)

    def showData_(self, _sender: Any) -> None:
        open_folder(self.cfg.home)

    def showLog_(self, _sender: Any) -> None:
        open_folder(self.cfg.logs_dir)

    def moreInfo_(self, _sender: Any) -> None:
        webbrowser.open(PROJECT_URL)

    def tick_(self, _timer: Any) -> None:
        svc = self.service
        if self.pending_open and (svc.ready.is_set() or time.monotonic() > self.started + 20):
            self.pending_open = False
            if not svc.failed:
                self.showWindow_(None)
                self.askStartAtLogin()
        text = t("Palvelu pysähtyi, katso loki", "Service stopped, see the log") if svc.failed \
            else state_text(svc.status())
        if text != self.last:
            self.last = text
            self.state_item.setTitle_(text)
            self.item.button().setToolTip_(f"OpenHolter: {text}")

    # ------------------------------------------------------------------ window

    @objc.python_method
    def _make_window(self) -> None:
        conf = WebKit.WKWebViewConfiguration.alloc().init()
        web = WebKit.WKWebView.alloc().initWithFrame_configuration_(((0, 0), (1280, 860)), conf)
        web.setNavigationDelegate_(self)
        web.setUIDelegate_(self)
        web.setAllowsMagnification_(True)
        if web.respondsToSelector_("setInspectable:"):  # Safari's Web Inspector, macOS 13.3+
            web.setInspectable_(True)
        zoom = Foundation.NSUserDefaults.standardUserDefaults().floatForKey_(ZOOM_KEY)
        if zoom > 0:
            web.setPageZoom_(zoom)

        style = (AppKit.NSWindowStyleMaskTitled | AppKit.NSWindowStyleMaskClosable
                 | AppKit.NSWindowStyleMaskMiniaturizable | AppKit.NSWindowStyleMaskResizable)
        win = AppKit.NSWindow.alloc().initWithContentRect_styleMask_backing_defer_(
            ((0, 0), (1280, 860)), style, AppKit.NSBackingStoreBuffered, False)
        win.setTitle_("OpenHolter")
        win.setReleasedWhenClosed_(False)
        win.setMinSize_((800, 560))
        win.setContentView_(web)
        win.setDelegate_(self)
        win.setCollectionBehavior_(AppKit.NSWindowCollectionBehaviorFullScreenPrimary)
        if not win.setFrameUsingName_("OpenHolterMain"):
            win.center()
        win.setFrameAutosaveName_("OpenHolterMain")
        self.window, self.web = win, web
        web.loadRequest_(Foundation.NSURLRequest.requestWithURL_(Foundation.NSURL.URLWithString_(url(self.cfg))))

    def windowWillClose_(self, _note: Any) -> None:
        # Drop the page with the window: its live stream need not run in the background.
        if self.web is not None:
            self.web.stopLoading()
            self.web.loadHTMLString_baseURL_("", None)
        self.window, self.web = None, None
        if not self.quitting:
            AppKit.NSApp.setActivationPolicy_(AppKit.NSApplicationActivationPolicyAccessory)

    def reloadPage_(self, _sender: Any) -> None:
        if self.web is not None:
            self.web.reload()

    @objc.python_method
    def _zoom(self, z: float) -> None:
        if self.web is not None:
            z = max(0.5, min(3.0, z))
            self.web.setPageZoom_(z)
            Foundation.NSUserDefaults.standardUserDefaults().setFloat_forKey_(z, ZOOM_KEY)

    def zoomReset_(self, _sender: Any) -> None:
        self._zoom(1.0)

    def zoomIn_(self, _sender: Any) -> None:
        if self.web is not None:
            self._zoom(self.web.pageZoom() * 1.1)

    def zoomOut_(self, _sender: Any) -> None:
        if self.web is not None:
            self._zoom(self.web.pageZoom() / 1.1)

    # ------------------------------------------------------------------ app

    def applicationShouldHandleReopen_hasVisibleWindows_(self, _app: Any, _visible: bool) -> bool:
        self.showWindow_(None)  # the app opened again from Finder or the Dock
        return True

    def applicationShouldTerminate_(self, _app: Any) -> int:
        status = self.service.status() or {}
        if status.get("recording"):
            pressed = _alert(t("Tallennus on käynnissä", "A recording is in progress"),
                             t("Jos lopetat OpenHolterin, tallennus päättyy. Ikkunan voi sulkea lopettamatta.",
                               "Quitting OpenHolter ends the recording. You can close the window without quitting."),
                             [t("Peru", "Cancel"), t("Lopeta silti", "Quit Anyway")], AppKit.NSAlertStyleWarning)
            if pressed != 1:
                return AppKit.NSTerminateCancel
        self.quitting = True
        self.state_item.setTitle_(t("Lopetetaan…", "Quitting…"))
        if self.window is not None:
            self.window.close()
        self.service.stop()
        return AppKit.NSTerminateNow

    # ------------------------------------------------------------------ web view: navigation

    @objc.python_method
    def _ours(self, u: Any) -> bool:
        if u is None:
            return True
        scheme = (u.scheme() or "").lower()
        if scheme in ("blob", "data", "about"):
            return True
        if scheme not in ("http", "https"):
            return False
        mine = urlparse(url(self.cfg))
        return (u.host(), int(u.port() or 80)) == (mine.hostname, mine.port)

    @objc.python_method
    def _open_outside(self, u: Any) -> None:
        AppKit.NSWorkspace.sharedWorkspace().openURL_(u)

    def webView_decidePolicyForNavigationAction_decisionHandler_(self, _web: Any, action: Any, handler: Any) -> None:
        u = action.request().URL()
        if action.shouldPerformDownload():
            handler(WebKit.WKNavigationActionPolicyDownload)
        elif not self._ours(u):
            self._open_outside(u)  # links away from OpenHolter open in the user's own browser
            handler(WebKit.WKNavigationActionPolicyCancel)
        else:
            handler(WebKit.WKNavigationActionPolicyAllow)

    def webView_decidePolicyForNavigationResponse_decisionHandler_(self, _web: Any, response: Any, handler: Any) -> None:
        r = response.response()
        disposition = ""
        if hasattr(r, "valueForHTTPHeaderField_"):
            disposition = str(r.valueForHTTPHeaderField_("Content-Disposition") or "")
        if not response.canShowMIMEType() or disposition.lower().startswith("attachment"):
            handler(WebKit.WKNavigationResponsePolicyDownload)
        else:
            handler(WebKit.WKNavigationResponsePolicyAllow)

    def webView_navigationAction_didBecomeDownload_(self, _web: Any, _action: Any, download: Any) -> None:
        download.setDelegate_(self)

    def webView_navigationResponse_didBecomeDownload_(self, _web: Any, _response: Any, download: Any) -> None:
        download.setDelegate_(self)

    def webView_didReceiveAuthenticationChallenge_completionHandler_(self, _web: Any, challenge: Any, handler: Any) -> None:
        """The interface's password (Settings), asked in a native dialog. Not stored anywhere."""
        space = challenge.protectionSpace()
        if space.authenticationMethod() != Foundation.NSURLAuthenticationMethodHTTPBasic:
            handler(Foundation.NSURLSessionAuthChallengePerformDefaultHandling, None)
            return
        cred = self._ask_login(challenge.previousFailureCount() > 0)
        if cred is None:
            handler(Foundation.NSURLSessionAuthChallengeCancelAuthenticationChallenge, None)
        else:
            handler(Foundation.NSURLSessionAuthChallengeUseCredential, cred)

    @objc.python_method
    def _ask_login(self, retry: bool) -> Any:
        a = AppKit.NSAlert.alloc().init()
        a.setMessageText_(t("Kirjaudu OpenHolteriin", "Sign in to OpenHolter"))
        a.setInformativeText_(t("Väärä tunnus tai salasana." if retry else "Käyttöliittymä on suojattu salasanalla.",
                                "Wrong username or password." if retry else "The interface is protected by a password."))
        a.addButtonWithTitle_(t("Kirjaudu", "Sign In"))
        a.addButtonWithTitle_(t("Peru", "Cancel"))
        box = AppKit.NSView.alloc().initWithFrame_(((0, 0), (240, 54)))
        user = AppKit.NSTextField.alloc().initWithFrame_(((0, 30), (240, 24)))
        user.setStringValue_(self.cfg.auth.username)
        pw = AppKit.NSSecureTextField.alloc().initWithFrame_(((0, 0), (240, 24)))
        pw.setPlaceholderString_(t("Salasana", "Password"))
        box.addSubview_(user)
        box.addSubview_(pw)
        a.setAccessoryView_(box)
        a.window().setInitialFirstResponder_(pw)
        AppKit.NSApp.activateIgnoringOtherApps_(True)
        if a.runModal() != AppKit.NSAlertFirstButtonReturn:
            return None
        return Foundation.NSURLCredential.credentialWithUser_password_persistence_(
            user.stringValue(), pw.stringValue(), Foundation.NSURLCredentialPersistenceForSession)

    def webViewWebContentProcessDidTerminate_(self, web: Any) -> None:
        log.warning("web content process ended; reloading")
        web.reload()

    # ------------------------------------------------------------------ web view: downloads (the PDF report)

    def download_decideDestinationUsingResponse_suggestedFilename_completionHandler_(
            self, download: Any, _response: Any, name: str, handler: Any) -> None:
        folder = Path("~/Downloads").expanduser()
        folder.mkdir(exist_ok=True)
        dest = _unique(folder, str(name or "openholter"))
        self.downloads[id(download)] = dest
        handler(Foundation.NSURL.fileURLWithPath_(str(dest)))

    def downloadDidFinish_(self, download: Any) -> None:
        dest = self.downloads.pop(id(download), None)
        if dest is not None:
            log.info("downloaded %s", dest)
            AppKit.NSWorkspace.sharedWorkspace().openURL_(Foundation.NSURL.fileURLWithPath_(str(dest)))

    def download_didFailWithError_resumeData_(self, download: Any, error: Any, _data: Any) -> None:
        self.downloads.pop(id(download), None)
        log.warning("download failed: %s", error)

    # ------------------------------------------------------------------ web view: windows and dialogs

    def webView_createWebViewWithConfiguration_forNavigationAction_windowFeatures_(
            self, web: Any, _conf: Any, action: Any, _features: Any) -> Any:
        u = action.request().URL()
        if self._ours(u):
            web.loadRequest_(action.request())  # one window: open it here
        else:
            self._open_outside(u)
        return None

    def webView_runJavaScriptAlertPanelWithMessage_initiatedByFrame_completionHandler_(
            self, _web: Any, message: str, _frame: Any, handler: Any) -> None:
        _alert("OpenHolter", str(message), ["OK"])
        handler()

    def webView_runJavaScriptConfirmPanelWithMessage_initiatedByFrame_completionHandler_(
            self, _web: Any, message: str, _frame: Any, handler: Any) -> None:
        handler(_alert("OpenHolter", str(message), ["OK", t("Peru", "Cancel")]) == 0)

    def webView_runOpenPanelWithParameters_initiatedByFrame_completionHandler_(
            self, _web: Any, params: Any, _frame: Any, handler: Any) -> None:
        """A file input (Import recording): WKWebView shows no file dialog unless the app does."""
        panel = AppKit.NSOpenPanel.openPanel()
        folders = bool(params.allowsDirectories())  # Import folder: an <input webkitdirectory>
        panel.setCanChooseFiles_(not folders)
        panel.setCanChooseDirectories_(folders)
        panel.setAllowsMultipleSelection_(bool(params.allowsMultipleSelection()))
        if not folders:
            panel.setAllowedFileTypes_(["zip"])
        panel.setPrompt_(t("Tuo", "Import"))
        AppKit.NSApp.activateIgnoringOtherApps_(True)
        if self.window is not None:
            panel.beginSheetModalForWindow_completionHandler_(
                self.window, lambda result: handler(panel.URLs() if result == AppKit.NSModalResponseOK else None))
        else:
            handler(panel.URLs() if panel.runModal() == AppKit.NSModalResponseOK else None)


def run(service: Service, cfg: Any, open_window: bool) -> None:
    app = AppKit.NSApplication.sharedApplication()
    app.setActivationPolicy_(AppKit.NSApplicationActivationPolicyAccessory)  # menu bar only until the window opens
    ctl = Controller.alloc().initWithService_cfg_openWindow_(service, cfg, open_window)
    app.setDelegate_(ctl)
    ctl.setUp()
    app.run()
