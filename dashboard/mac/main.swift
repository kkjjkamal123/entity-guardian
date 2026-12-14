// ENTITY Guardian for macOS: a native window around the dashboard the Pi serves.
// Build: sh build.sh   Pi address: defaults write com.entity.guardian url http://<pi-ip>:8080
import AppKit
import WebKit

let defaultURL = "http://192.168.0.9:8080"
let canvas = NSColor.black
let markPath = "M13,0h8v1h-8zM13,1h8v1h-8zM15,2h4v1h-4zM15,3h4v1h-4zM15,4h4v1h-4zM15,5h4v1h-4zM15,6h4v1h-4zM11,7h12v1h-12zM9,8h16v1h-16zM7,9h6v1h-6zM21,9h6v1h-6zM28,9h2v1h-2zM6,10h5v1h-5zM23,10h8v1h-8zM5,11h4v1h-4zM25,11h6v1h-6zM4,12h4v1h-4zM26,12h4v1h-4zM3,13h4v1h-4zM12,13h12v1h-12zM27,13h4v1h-4zM3,14h3v1h-3zM10,14h3v1h-3zM23,14h1v1h-1zM28,14h3v1h-3zM2,15h3v1h-3zM10,15h1v1h-1zM14,15h10v1h-10zM29,15h3v1h-3zM2,16h3v1h-3zM10,16h1v1h-1zM14,16h10v1h-10zM29,16h3v1h-3zM1,17h3v1h-3zM10,17h1v1h-1zM12,17h5v1h-5zM30,17h3v1h-3zM1,18h3v1h-3zM10,18h1v1h-1zM12,18h4v1h-4zM30,18h3v1h-3zM1,19h2v1h-2zM10,19h1v1h-1zM12,19h2v1h-2zM31,19h2v1h-2zM1,20h2v1h-2zM10,20h1v1h-1zM12,20h2v1h-2zM31,20h2v1h-2zM0,21h3v1h-3zM10,21h1v1h-1zM13,21h11v1h-11zM31,21h3v1h-3zM0,22h3v1h-3zM10,22h1v1h-1zM23,22h1v1h-1zM31,22h3v1h-3zM0,23h3v1h-3zM10,23h1v1h-1zM13,23h11v1h-11zM31,23h3v1h-3zM0,24h3v1h-3zM10,24h1v1h-1zM12,24h2v1h-2zM31,24h3v1h-3zM1,25h2v1h-2zM10,25h1v1h-1zM12,25h2v1h-2zM31,25h2v1h-2zM1,26h2v1h-2zM10,26h1v1h-1zM12,26h4v1h-4zM31,26h2v1h-2zM1,27h3v1h-3zM10,27h1v1h-1zM12,27h5v1h-5zM30,27h3v1h-3zM1,28h3v1h-3zM10,28h1v1h-1zM14,28h10v1h-10zM30,28h3v1h-3zM2,29h3v1h-3zM10,29h1v1h-1zM14,29h10v1h-10zM29,29h3v1h-3zM2,30h3v1h-3zM10,30h3v1h-3zM23,30h1v1h-1zM29,30h3v1h-3zM3,31h3v1h-3zM12,31h12v1h-12zM28,31h3v1h-3zM3,32h4v1h-4zM27,32h4v1h-4zM4,33h4v1h-4zM26,33h4v1h-4zM5,34h4v1h-4zM25,34h4v1h-4zM6,35h5v1h-5zM23,35h5v1h-5zM7,36h6v1h-6zM21,36h6v1h-6zM9,37h16v1h-16zM11,38h12v1h-12zM15,39h4v1h-4z" // the ENTITY Guardian mark, 34 x 40 cells

final class DragBar: NSView { // the web view covers the title bar; this strip keeps the window movable
    override func mouseDown(with e: NSEvent) { e.clickCount == 2 ? window?.zoom(nil) : window?.performDrag(with: e) }
}

final class App: NSObject, NSApplicationDelegate, WKNavigationDelegate, WKScriptMessageHandler {
    var win: NSWindow!, web: WKWebView!, retry: Timer?
    var url: String { UserDefaults.standard.string(forKey: "url") ?? defaultURL }

    func applicationDidFinishLaunching(_ n: Notification) {
        let cfg = WKWebViewConfiguration()
        cfg.userContentController.addUserScript(WKUserScript(source: "document.documentElement.classList.add('in-app')",
                                                             injectionTime: .atDocumentEnd, forMainFrameOnly: true))
        cfg.userContentController.add(self, name: "setURL")
        web = WKWebView(frame: .zero, configuration: cfg)
        web.navigationDelegate = self
        web.setValue(false, forKey: "drawsBackground")
        web.alphaValue = 0
        win = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 1520, height: 980),
                       styleMask: [.titled, .closable, .miniaturizable, .resizable, .fullSizeContentView], backing: .buffered, defer: false)
        win.title = "ENTITY Guardian"
        win.titlebarAppearsTransparent = true
        win.titleVisibility = .hidden
        win.backgroundColor = canvas
        win.minSize = NSSize(width: 1100, height: 700)
        let root = NSView()
        web.translatesAutoresizingMaskIntoConstraints = false
        let bar = DragBar(); bar.translatesAutoresizingMaskIntoConstraints = false
        root.addSubview(web); root.addSubview(bar)
        NSLayoutConstraint.activate([
            web.leadingAnchor.constraint(equalTo: root.leadingAnchor), web.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            web.topAnchor.constraint(equalTo: root.topAnchor), web.bottomAnchor.constraint(equalTo: root.bottomAnchor),
            bar.leadingAnchor.constraint(equalTo: root.leadingAnchor), bar.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            bar.topAnchor.constraint(equalTo: root.topAnchor), bar.heightAnchor.constraint(equalToConstant: 28)])
        win.contentView = root
        win.center()
        win.setFrameAutosaveName("main")
        win.makeKeyAndOrderFront(nil)
        buildMenu()
        load()
    }

    func load() {
        retry?.invalidate()
        if let u = URL(string: url) { web.load(URLRequest(url: u, cachePolicy: .reloadIgnoringLocalCacheData, timeoutInterval: 4)) }
    }

    // Pi unreachable: a page in the same style that keeps retrying and lets you change the address
    func standBy() {
        let page = """
        <html><head><style>
        body{margin:0;height:100vh;display:grid;place-items:center;background:#000;color:#edeff2;font:15px -apple-system,sans-serif}
        @keyframes rise{from{opacity:0;transform:translateY(10px)}} @keyframes breathe{50%{opacity:.55}}
        .c{text-align:center;max-width:470px;animation:rise .6s cubic-bezier(.2,.8,.2,1) both}
        svg{display:block;margin:0 auto 26px;animation:breathe 2.4s ease-in-out infinite}
        h1{font-size:24px;font-weight:650;margin:0 0 8px} p{color:#9097a3;margin:0 0 24px;line-height:1.5}
        code{color:#edeff2;font:13px ui-monospace,monospace} form{display:flex;gap:10px}
        input{flex:1;height:42px;border-radius:11px;border:1px solid rgba(255,255,255,.16);background:#0d0f12;color:#edeff2;padding:0 13px;font:13px ui-monospace,monospace;outline:none;transition:border-color .2s}
        input:focus{border-color:#fff} button{height:42px;padding:0 20px;border:0;border-radius:11px;background:#f5f5f7;color:#000;font:600 14px -apple-system;cursor:pointer;transition:transform .12s}
        button:active{transform:scale(.97)} .s{margin-top:18px;color:#5c636e;font-size:12.5px;display:flex;gap:9px;justify-content:center;align-items:center}
        .sp{width:11px;height:11px;border-radius:50%;border:2px solid rgba(255,255,255,.14);border-top-color:#fff;animation:r .8s linear infinite} @keyframes r{to{transform:rotate(360deg)}}
        </style></head><body><div class="c">
        <svg width="71" height="84" viewBox="0 0 34 40" shape-rendering="crispEdges"><path fill="#fff" d="\(markPath)"/></svg>
        <h1>Reaching the guardian</h1>
        <p>ENTITY Guardian connects to the dashboard served by the Raspberry Pi. Start it with <code>python3 dashboard/server.py</code>, or point the app at another address.</p>
        <form onsubmit="webkit.messageHandlers.setURL.postMessage(this.u.value);return false">
        <input name="u" value="\(url)" spellcheck="false"><button>Connect</button></form>
        <div class="s"><span class="sp"></span>Retrying automatically</div></div></body></html>
        """
        web.loadHTMLString(page, baseURL: nil)
        retry = Timer.scheduledTimer(withTimeInterval: 3, repeats: false) { [weak self] _ in self?.load() }
    }

    func webView(_ w: WKWebView, didFinish n: WKNavigation!) { // fade the page in once it has painted
        NSAnimationContext.runAnimationGroup { c in c.duration = 0.35; w.animator().alphaValue = 1 }
    }
    func webView(_ w: WKWebView, didFailProvisionalNavigation n: WKNavigation!, withError e: Error) { standBy() }
    func webView(_ w: WKWebView, didFail n: WKNavigation!, withError e: Error) { standBy() }

    func userContentController(_ c: WKUserContentController, didReceive m: WKScriptMessage) {
        guard let s = m.body as? String, let u = URL(string: s.trimmingCharacters(in: .whitespaces)),
              u.scheme == "http" || u.scheme == "https" else { return }
        UserDefaults.standard.set(u.absoluteString, forKey: "url")
        load()
    }

    @objc func reload() { load() }
    @objc func show(_ m: NSMenuItem) { web.evaluateJavaScript("window.entityGo && entityGo('\(m.representedObject as! String)')") }
    @objc func about() {
        let credits = NSMutableAttributedString(string: "Predictive runtime protection for software-defined vehicles.\nQNX 8.0 · Raspberry Pi 5 · STM32 safety node\n\nENTITY · kkjj.me",
            attributes: [.font: NSFont.systemFont(ofSize: 11), .foregroundColor: NSColor.secondaryLabelColor])
        let para = NSMutableParagraphStyle(); para.alignment = .center
        credits.addAttribute(.paragraphStyle, value: para, range: NSRange(location: 0, length: credits.length))
        NSApp.orderFrontStandardAboutPanel(options: [.credits: credits, .applicationVersion: "1.0", .version: "", NSApplication.AboutPanelOptionKey(rawValue: "Copyright"): "© 2026 ENTITY"])
        NSApp.activate(ignoringOtherApps: true)
    }

    func buildMenu() {
        let main = NSMenu(), appItem = NSMenuItem(), app = NSMenu()
        app.addItem(withTitle: "About ENTITY Guardian", action: #selector(about), keyEquivalent: "").target = self
        app.addItem(.separator())
        app.addItem(withTitle: "Hide ENTITY Guardian", action: #selector(NSApplication.hide(_:)), keyEquivalent: "h")
        app.addItem(withTitle: "Quit ENTITY Guardian", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        appItem.submenu = app
        let editItem = NSMenuItem(), edit = NSMenu(title: "Edit")
        edit.addItem(withTitle: "Cut", action: #selector(NSText.cut(_:)), keyEquivalent: "x")
        edit.addItem(withTitle: "Copy", action: #selector(NSText.copy(_:)), keyEquivalent: "c")
        edit.addItem(withTitle: "Paste", action: #selector(NSText.paste(_:)), keyEquivalent: "v")
        edit.addItem(withTitle: "Select All", action: #selector(NSText.selectAll(_:)), keyEquivalent: "a")
        editItem.submenu = edit
        let viewItem = NSMenuItem(), view = NSMenu(title: "View")
        for (i, v) in ["Overview", "Protection", "Decisions", "Results"].enumerated() {
            let it = view.addItem(withTitle: v, action: #selector(show(_:)), keyEquivalent: "\(i + 1)")
            it.target = self; it.representedObject = v.lowercased()
        }
        view.addItem(.separator())
        view.addItem(withTitle: "Reload", action: #selector(reload), keyEquivalent: "r").target = self
        view.addItem(withTitle: "Enter Full Screen", action: #selector(NSWindow.toggleFullScreen(_:)), keyEquivalent: "f")
        viewItem.submenu = view
        let winItem = NSMenuItem(), wm = NSMenu(title: "Window")
        wm.addItem(withTitle: "Minimize", action: #selector(NSWindow.performMiniaturize(_:)), keyEquivalent: "m")
        wm.addItem(withTitle: "Zoom", action: #selector(NSWindow.performZoom(_:)), keyEquivalent: "")
        winItem.submenu = wm; NSApp.windowsMenu = wm
        [appItem, editItem, viewItem, winItem].forEach(main.addItem)
        NSApp.mainMenu = main
    }

    func applicationShouldTerminateAfterLastWindowClosed(_ s: NSApplication) -> Bool { true }
}

let app = NSApplication.shared, delegate = App()
app.delegate = delegate
app.setActivationPolicy(.regular)
app.activate(ignoringOtherApps: true)
app.run()
