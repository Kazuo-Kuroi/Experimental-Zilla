/* SPDX-License-Identifier: MPL-1.1 */

#include "nsCOMPtr.h"
#include "nsEmbedAPI.h"
#include "nsEmbedCID.h"
#include "nsIAppShell.h"
#include "nsIBaseWindow.h"
#include "nsIChannel.h"
#include "nsIInputStream.h"
#include "nsIIOService.h"
#include "nsILocalFile.h"
#include "nsIURI.h"
#include "nsIWebBrowser.h"
#include "nsIWebBrowserChrome.h"
#include "nsIWebBrowserSetup.h"
#include "nsIWebNavigation.h"
#include "nsIXlibAppShell.h"
#include "nsProfileDirServiceProvider.h"
#include "nsString.h"
#include "nsWidgetsCID.h"
#include "nsXPIDLString.h"
#include "BrowserWindow.h"

#include <stdio.h>
#include <string.h>
#include <string>

static NS_DEFINE_CID(kAppShellCID, NS_APPSHELL_CID);

class BrowserChrome : public nsIWebBrowserChrome
{
public:
  BrowserChrome(BrowserWindow& window, nsIWebBrowser* browser)
    : window_(window), browser_(browser), flags_(CHROME_DEFAULT) {}
  virtual ~BrowserChrome() {}

  NS_DECL_ISUPPORTS

  NS_IMETHOD SetStatus(PRUint32, const PRUnichar*) { return NS_OK; }
  NS_IMETHOD GetWebBrowser(nsIWebBrowser** browser)
  {
    *browser = browser_;
    NS_IF_ADDREF(*browser);
    return NS_OK;
  }
  NS_IMETHOD SetWebBrowser(nsIWebBrowser* browser)
  {
    if (browser && browser != browser_)
      return NS_ERROR_NOT_IMPLEMENTED;
    browser_ = browser;
    return NS_OK;
  }
  NS_IMETHOD GetChromeFlags(PRUint32* flags)
  {
    *flags = flags_;
    return NS_OK;
  }
  NS_IMETHOD SetChromeFlags(PRUint32 flags)
  {
    flags_ = flags;
    return NS_OK;
  }
  NS_IMETHOD DestroyBrowserWindow()
  {
    window_.RequestClose();
    return NS_OK;
  }
  NS_IMETHOD SizeBrowserTo(PRInt32, PRInt32) { return NS_ERROR_NOT_IMPLEMENTED; }
  NS_IMETHOD ShowAsModal() { return NS_ERROR_NOT_IMPLEMENTED; }
  NS_IMETHOD IsWindowModal(PRBool* modal)
  {
    *modal = PR_FALSE;
    return NS_OK;
  }
  NS_IMETHOD ExitModalEventLoop(nsresult) { return NS_ERROR_NOT_IMPLEMENTED; }

private:
  BrowserWindow& window_;
  nsIWebBrowser* browser_; // Borrowed from GeckoBrowser.
  PRUint32 flags_;
};

NS_IMPL_ISUPPORTS1(BrowserChrome, nsIWebBrowserChrome)

class GeckoBrowser : public BrowserBackend
{
public:
  GeckoBrowser(BrowserWindow& window, nsIXlibAppShell* shell)
    : window_(window), shell_(shell), ticks_(0) {}
  ~GeckoBrowser()
  {
    window_.Connect(0);
    if (base_)
      base_->Destroy();
    if (browser_)
      browser_->SetContainerWindow(nsnull);
  }
  nsresult Create()
  {
    nsresult rv;
    browser_ = do_CreateInstance(NS_WEBBROWSER_CONTRACTID, &rv);
    NS_ENSURE_SUCCESS(rv, rv);
    chrome_ = new BrowserChrome(window_, browser_);
    NS_ENSURE_TRUE(chrome_, NS_ERROR_OUT_OF_MEMORY);
    rv = browser_->SetContainerWindow(chrome_);
    NS_ENSURE_SUCCESS(rv, rv);
    base_ = do_QueryInterface(browser_, &rv);
    NS_ENSURE_SUCCESS(rv, rv);
    navigation_ = do_QueryInterface(browser_, &rv);
    NS_ENSURE_SUCCESS(rv, rv);

    rv = base_->InitWindow(reinterpret_cast<void*>(window_.ContentWindow()),
                           nsnull, 0, 0, window_.ContentWidth(),
                           window_.ContentHeight());
    NS_ENSURE_SUCCESS(rv, rv);
    // Keep session Back/Forward without opening the legacy Mork history DB.
    nsCOMPtr<nsIWebBrowserSetup> setup = do_QueryInterface(browser_, &rv);
    NS_ENSURE_SUCCESS(rv, rv);
    rv = setup->SetProperty(nsIWebBrowserSetup::SETUP_USE_GLOBAL_HISTORY, PR_FALSE);
    NS_ENSURE_SUCCESS(rv, rv);

    rv = base_->Create();
    NS_ENSURE_SUCCESS(rv, rv);
    rv = base_->SetVisibility(PR_TRUE);
    NS_ENSURE_SUCCESS(rv, rv);
    window_.Connect(this);
    return NS_OK;
  }

  virtual bool Load(const char* url)
  {
    return NS_SUCCEEDED(navigation_->LoadURI(NS_ConvertUTF8toUTF16(url).get(),
        nsIWebNavigation::LOAD_FLAGS_NONE, nsnull, nsnull, nsnull));
  }
  virtual void Back() { navigation_->GoBack(); }
  virtual void Forward() { navigation_->GoForward(); }
  virtual void Reload() { navigation_->Reload(nsIWebNavigation::LOAD_FLAGS_NONE); }
  virtual void Stop() { navigation_->Stop(nsIWebNavigation::STOP_ALL); }
  virtual void Resize(int width, int height)
  {
    base_->SetPositionAndSize(0, 0, width, height, PR_TRUE);
  }
  virtual void Pump()
  {
    shell_->PumpEvents();
    if (++ticks_ < 10)
      return;
    ticks_ = 0;

    nsCOMPtr<nsIURI> uri;
    nsCAutoString spec;
    if (NS_SUCCEEDED(navigation_->GetCurrentURI(getter_AddRefs(uri))) &&
        uri && NS_SUCCEEDED(uri->GetSpec(spec)) && location_ != spec.get()) {
      location_ = spec.get();
      window_.SetLocation(location_.c_str());
    }

    nsXPIDLString title;
    if (NS_SUCCEEDED(base_->GetTitle(getter_Copies(title)))) {
      NS_ConvertUTF16toUTF8 utf8(title);
      if (title_ != utf8.get()) {
        title_ = utf8.get();
        window_.SetTitle(title_.c_str());
      }
    }

    PRBool back = PR_FALSE;
    PRBool forward = PR_FALSE;
    navigation_->GetCanGoBack(&back);
    navigation_->GetCanGoForward(&forward);
    window_.SetHistory(back, forward);
  }

private:
  BrowserWindow& window_;
  nsCOMPtr<nsIXlibAppShell> shell_;
  nsCOMPtr<nsIWebBrowserChrome> chrome_;
  nsCOMPtr<nsIWebBrowser> browser_;
  nsCOMPtr<nsIBaseWindow> base_;
  nsCOMPtr<nsIWebNavigation> navigation_;
  std::string location_;
  std::string title_;
  unsigned int ticks_;
};

static nsresult CheckChromeResources()
{
  nsresult rv;
  nsCOMPtr<nsIIOService> io = do_GetService("@mozilla.org/network/io-service;1", &rv);
  NS_ENSURE_SUCCESS(rv, rv);

  const char* sheets[] = {
    "chrome://global/content/xul.css",
    "chrome://global/skin/xulscrollbars.css"
  };
  for (unsigned int i = 0; i < sizeof(sheets) / sizeof(sheets[0]); ++i) {
    nsCOMPtr<nsIChannel> channel;
    rv = io->NewChannel(nsDependentCString(sheets[i]), nsnull, nsnull,
                        getter_AddRefs(channel));
    NS_ENSURE_SUCCESS(rv, rv);
    nsCOMPtr<nsIInputStream> stream;
    rv = channel->Open(getter_AddRefs(stream));
    NS_ENSURE_SUCCESS(rv, rv);
    stream->Close();
  }
  return NS_OK;
}

static nsresult RunBrowser(BrowserWindow& window, const char* profilePath,
                           const char* url)
{
  nsresult rv;
  nsCOMPtr<nsIAppShell> app = do_CreateInstance(kAppShellCID, &rv);
  NS_ENSURE_SUCCESS(rv, rv);
  nsCOMPtr<nsIXlibAppShell> pump = do_QueryInterface(app, &rv);
  NS_ENSURE_SUCCESS(rv, rv);

  char name[] = "retrozilla-fltk";
  char* args[] = { name, 0 };
  int argc = 1;
  rv = app->Create(&argc, args);
  NS_ENSURE_SUCCESS(rv, rv);
  rv = app->Spinup();
  NS_ENSURE_SUCCESS(rv, rv);

  nsCOMPtr<nsILocalFile> profileDir;
  nsCOMPtr<nsProfileDirServiceProvider> profile;
  rv = NS_NewNativeLocalFile(nsDependentCString(profilePath), PR_TRUE,
                             getter_AddRefs(profileDir));
  if (NS_SUCCEEDED(rv))
    rv = NS_NewProfileDirServiceProvider(PR_TRUE, getter_AddRefs(profile));
  if (NS_SUCCEEDED(rv))
    rv = profile->Register();
  if (NS_SUCCEEDED(rv))
    rv = profile->SetProfileDir(profileDir);
  if (NS_SUCCEEDED(rv)) {
    window.Open();
    {
      GeckoBrowser browser(window, pump);
      rv = browser.Create();
      if (NS_SUCCEEDED(rv)) {
        if (browser.Load(url))
          window.Run();
        else
          rv = NS_ERROR_FAILURE;
      }
    }
    profile->Shutdown();
  }
  app->Spindown();
  return rv;
}

int main(int argc, char** argv)
{
  if (argc == 2 && !strcmp(argv[1], "--help")) {
    puts("Usage: retrozilla-fltk /absolute/runtime /absolute/profile [URL]");
    return 0;
  }

  if (argc < 3 || argc > 4 || argv[1][0] != '/' || argv[2][0] != '/') {
    fputs("Usage: retrozilla-fltk /absolute/runtime /absolute/profile [URL]\n", stderr);
    return 2;
  }

  // Keep the FLTK X window alive through Gecko profile and XPCOM shutdown.
  BrowserWindow window;
  nsCOMPtr<nsILocalFile> runtime;
  nsresult rv = NS_NewNativeLocalFile(nsDependentCString(argv[1]), PR_TRUE,
                                      getter_AddRefs(runtime));
  if (NS_SUCCEEDED(rv))
    rv = NS_InitEmbedding(runtime, nsnull);
  if (NS_SUCCEEDED(rv)) {
    rv = CheckChromeResources();
    if (NS_SUCCEEDED(rv))
      rv = RunBrowser(window, argv[2], argc == 4 ? argv[3] : "about:blank");
    else
      fputs("Gecko could not open its chrome stylesheets. Check the runtime and component registry.\n",
            stderr);
    runtime = nsnull;
    NS_TermEmbedding();
  }
  if (NS_FAILED(rv))
    fprintf(stderr, "RetroZilla FLTK failed to start or load its initial URL (0x%08x).\n",
            static_cast<unsigned int>(rv));
  return NS_FAILED(rv) ? 1 : 0;
}
