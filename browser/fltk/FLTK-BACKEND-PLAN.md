# Native FLTK backend for Gecko

## Target

Add `--enable-default-toolkit=fltk` to RetroZilla's Gecko 1.8.1 tree. The
first platform is Linux/X11 with FLTK 1.3. The normal Firefox-derived
RetroZilla Browser executable should start with its existing XUL interface
and profile support. Gecko should create FLTK-backed widgets and paint page
content and XUL into FLTK-managed windows.

The current `browser/fltk` launcher is the reference build. It puts a native
FLTK toolbar around Gecko's Xlib child window. Keep it available during the
port as a control for rendering, input, and navigation. The new backend must
run without loading the old `widget_xlib` or `gfx_xlib` components, GTK, or
the Xt event loop. FLTK can use its normal X11 dependencies, and an
X11-specific operation can live in a small platform adapter where FLTK 1.3
cannot supply the required behavior.

Use C++98 and the tree's existing XPCOM conventions. Keep the existing
Windows and Unix build targets selectable without FLTK headers or libraries.
Support for FLTK on Windows or other platforms can be assessed once the
Linux backend passes the release gates.

## 1. Establish the baseline and build the new component

- Record the exact working Xlib and FLTK 1.3.11 test configurations. Run
  both with clean profiles and archive the build logs and local test pages.
  Track bundled NSS compatibility, persistent Mork history, and legacy
  compiler issues as baseline items with their own reproduction steps.
- Add an opt-in toolkit selection in `configure.in` and its checked-in
  generated `configure`. Carry the toolkit choice and FLTK flags through
  `config/autoconf.mk.in`, `allmakefiles.sh`, the widget and graphics
  makefiles, and the browser packaging rules. Check FLTK's version, headers,
  and link flags during configuration. Keep shared and static component
  selection explicit.
- Add `widget/src/fltk/` and register the platform factories under the
  existing contracts in `widget/public/nsWidgetsCID.h`. Audit toolkit
  conditionals in XRE, the widget and graphics layers, and packaging. Keep
  platform capability checks separate from toolkit selection.
- Gate this step on clean configure and link tests, an actionable configure
  error when FLTK development files are missing, and a default build that
  leaves FLTK out of its dependency graph.

## 2. Own the event loop and native windows

- Implement `nsIAppShell` in the FLTK widget module. Use FLTK's event loop
  and watch Gecko's XPCOM event queue file descriptors with `Fl::add_fd`.
  Register and remove watchers with the queue's lifetime. Handle nested
  event loops, bounded dispatch, timer wakeups, and shutdown on the UI
  thread. Verify the actual `nsIAppShell` callers in this tree, including
  modal windows, before choosing how native-event dispatch is shared.
- Build the first `nsIWidget` implementation on `widget/src/xpwidgets`.
  Cover top-level, child, popup, and hidden windows. Define ownership of
  the FLTK window and its backing surface. Implement creation, move and
  resize, visibility, invalidation, clipping, coordinate conversion, and
  destruction during callbacks. Define which `GetNativeData` values are
  supported and audit callers that currently cast the native handle.
- Translate FLTK mouse, wheel, keyboard, text, focus, and activation
  events into the Gecko events consumed by the view manager and DOM. Test
  press and release pairs, key repeat, capture, popups, and focus transfer
  among the address bar, page, and modal dialogs. Keep raw X11 handling
  for gaps such as platform input methods behind the platform adapter.
- Gate this step on opening and closing a Gecko-created window under
  Xvfb, dispatching a worker-thread event while idle, surviving rapid
  show/resize/destroy sequences, and proving the loop sleeps when idle.

## 3. Paint Gecko content into FLTK windows

- Trace one paint from widget invalidation through `nsViewManager` and
  `nsIRenderingContext`. Prototype a software framebuffer attached to
  the FLTK widget. Reuse the tree's existing Cairo graphics code where its
  interfaces fit. Compare that path with the existing software rendering
  code by measuring paint correctness, resize behavior, and copy cost on
  the same pages. Review `gfx/src/cairo`, `gfx/cairo`, and `gfx/thebes`
  to determine which code is actually built in this Gecko configuration.
- Define the widget-to-surface contract for pixel format, stride, alpha,
  resize, device scale, clip regions, back buffers, and presentation of
  damaged areas. Use FLTK to present the pixels. Let Gecko retain layout
  and provide the drawing surface, images, text measurement, and painting
  paths required by its graphics interfaces.
- Provide font discovery, fallback, glyph measurement and drawing through
  the selected graphics path. Evaluate FreeType and Fontconfig reuse on
  Linux/X11. Verify that drawing advances agree with Gecko's text metrics,
  including selections, carets, combining marks, and bidirectional text.
  Carry forward the Xlib test's DPI cases for negative, zero, and positive
  `layout.css.dpi` preferences.
- Gate this step on rendered pixels for HTML text, images, CSS clipping,
  scrolling, and XUL controls. Compare against reference screenshots or
  pixel samples at fixed DPI and with known fonts. Verify repaint after
  occlusion, resizing, and repeated surface replacement.

## 4. Run the normal Firefox-derived browser

- Launch the normal `browser/app` executable with the FLTK toolkit and
  a clean profile. Verify that browser XUL, menus, tabs, context menus,
  page content, new windows, prompts, and modal loops work through the
  standard entry point. Cover session restore and persistent history
  with the normal profile path. Resolve the legacy history issue on its
  own merits before signing off on persistent history.
- Implement the platform services used by the Firefox UI and Gecko
  content. Cover clipboard and X11 primary selection, drag and drop,
  cursor and screen information, look and feel, file pickers, IME and
  composition, printing or print-to-file, and accessibility. Keep a table
  of each service, relevant Gecko contract, implementation owner, and
  verification status. Return a documented unsupported result for any
  capability that is explicitly deferred.
- Exercise the embedded launcher and standard browser against the same
  local HTML and HTTP fixtures. Verify HTTPS with a crypto-enabled
  runtime separately. Include profile locking, clean shutdown, and
  repeated open/close cycles. Track legacy plug-in support separately
  because its native-window contract can introduce an Xt dependency.

A crypto-enabled FLTK runtime negotiated TLS 1.3 with a loopback server and
rendered both HTML and its PNG subresource. The test CA was trusted only in
the disposable profile. A separate profile without that CA showed the
certificate warning and sent no HTTP request after cancellation. The build
used bundled NSS and a system NSPR with `PR_GetEnvSecure`.

### Platform services

| Service | Gecko entry point | Implementation | Verification |
| --- | --- | --- | --- |
| Clipboard and PRIMARY | `@mozilla.org/widget/clipboard;1` | FLTK clipboard and X11 selections | Unicode crossed between RetroZilla and a separate X client. Rich formats remain open. |
| Drag and drop | `@mozilla.org/widget/dragservice;1` | FLTK drag service and Gecko drop policy | External file and text drops, outgoing link and text drags, and drops between browser windows passed under Xvfb. |
| Cursors | `nsIWidget::SetCursor` | FLTK window cursors | Xvfb confirmed distinct arrow, crosshair, text, pointer, and hidden cursors. Custom cursor images remain unsupported. |
| Screen information | `@mozilla.org/gfx/screenmanager;1` | FLTK screen manager | Screen geometry and depth passed under Xvfb. Interactive multi-monitor coverage remains open. |
| Look and feel | `@mozilla.org/widget/lookandfeel;1` | FLTK system colors and shared Gecko preferences | Browser and XUL control smoke tests passed. |
| File picker | `@mozilla.org/filepicker;1` | Gecko's built-in XUL picker on FLTK windows | Open, cancel, and Save As passed in the stock browser. Folder and multiple-file selection remain unverified. |
| IME and composition | `NS_COMPOSITION_*`, `NS_TEXT_TEXT`, and `nsIKBStateControl` | FLTK X11 commits and composition cancellation | Compose, dead keys, multi-character commits, and cancellation on editor focus change passed under Xvfb. Inline preedit and desktop IME integration remain open. |
| Printing | `nsIDeviceContext::GetDeviceContextFor` and `nsIPrintingPromptService` | Gecko PostScript backend and shared Unix XUL print dialog | Print dialog open and cancel passed. Ghostscript verified text and PNG pixels from the stock browser’s PostScript file. Physical printer testing is outside the current verification scope. |
| Accessibility | `@mozilla.org/accessibilityService;1` | Gecko accessibility service | Verified HTML and XUL control names and roles, the HTML input value and focus, and a XUL button action under Xvfb. Desktop AT-SPI exposure remains open. |

## 5. Stabilize and qualify the backend

- Add repeatable Xvfb checks for startup, paint, user input, focus changes,
  navigation, modal behavior, and shutdown. Check clipboard and drag and
  drop against a second X application, and verify IME and window-manager
  behavior in an interactive X session.
- Build in C++98 mode and on an available older GCC toolchain. Record
  compiler, FLTK version, architecture, and configuration. Check Linux
  Xlib and GTK builds and the supported legacy Windows build where the
  toolchain is available. Compare component lists and dynamic dependencies
  for the FLTK build, including components loaded at runtime.
- Record frame time, idle CPU use, and damage-copy volume on representative
  pages. Use measurements to choose FLTK-specific optimizations such as
  coalescing damage, reducing copies, and reusing surfaces. Recheck input
  latency and pixel correctness after each optimization.

## Release gates

- The normal browser launches with `--enable-default-toolkit=fltk` on
  Linux/X11 and uses its regular XUL chrome and profile.
- Gecko renders HTML and XUL correctly, and the native input, clipboard,
  dialog, and window lifecycle tests pass.
- The packaged toolkit loads FLTK-backed widget and graphics components
  and passes the GTK, Xt event-loop, and legacy Xlib component checks.
- C++98 builds and the recorded legacy compiler checks pass. Any
  intentionally deferred platform capability or untested configuration
  appears in the release notes.
