# RetroZilla FLTK frontend

This single-window browser uses FLTK 1.3 for the address bar and navigation
controls. RetroZilla's Xlib widget and graphics backends render the page
inside an FLTK child window. The frontend needs X11 and Xt and has no GTK
dependency. It supports one page at a time, with Reload, Stop, and session
history for Back and Forward.

## 1. Build the RetroZilla Xlib runtime

Install the FLTK 1.3 development files so that `fltk-config --version` reports
1.3.x. The Gecko build also requires the usual RetroZilla toolchain, libIDL
2, and the X11/Xext/Xt development files. Use a separate object directory for
the Xlib build. From that directory, the core configure options are:

```sh
/path/to/Experimental-Zilla/configure \
  --enable-application=browser \
  --enable-default-toolkit=xlib \
  --enable-shared --disable-static --disable-libxul \
  --disable-gnomevfs --disable-gnomeui --disable-xprint --disable-tests
make
```

Some snapshots store build scripts without their executable bits. The top-level
configure script and the helper scripts it invokes need to be executable.
This branch's legacy Gecko sources may require a compatible compiler and
build dependencies. On GCC 14, the local smoke build used GNU89 for C,
GNU++98 with `-fpermissive` for C++, and `ac_cv_visibility_hidden=no` at
configure time. Set `PERL_HASH_SEED=0 PERL_PERTURB_KEYS=0` for incremental
builds with current Perl. The local smoke build used `--disable-crypto`
because the bundled NSS build failed on this host.

## 2. Build and launch the frontend

From the configured object directory with the Gecko runtime built:

```sh
make -C browser/fltk
runtime="$PWD/dist/bin"
profile_root=$(mktemp -d)
LD_LIBRARY_PATH="$runtime${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
  "$runtime/retrozilla-fltk" "$runtime" "$profile_root/profile" about:blank
```

Use a dedicated profile path for any profile you want to keep. The launcher
also accepts an absolute URL such as `file:///tmp/test.html` in place of
`about:blank`. Set `FLTK_CONFIG=/path/to/fltk-config` on the make command if
FLTK is installed outside your PATH.

## 3. Check on an X desktop

1. Load a local HTML page with a title, a link to a second page, a text
   input, and enough content to scroll. Check the page, title, and URL.
2. Click the link and try Back, Forward, and Reload. Use Stop during a
   slow load.
3. Resize the window and scroll. Type in the page's input, then click the
   address bar and enter a URL to check keyboard focus in both areas.
4. Close the window. The process should return to the shell.
