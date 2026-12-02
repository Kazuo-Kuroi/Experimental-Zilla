/* SPDX-License-Identifier: MPL-1.1 */

#ifdef USE_POSTSCRIPT
#include "nsDeviceContextSpecFactoryX.h"
#include "nsDeviceContextSpecXlib.h"
#include "nsPrintOptionsImpl.h"
#include "nsPrintSession.h"
#endif

#include "nsGfxCIID.h"
#include "nsIGenericFactory.h"
#include "nsIFltkPaintTarget.h"
#include "nsBlender.h"
#include "gfxImageFrame.h"
#include "nsIScreenManager.h"

#include <FL/Fl.H>
#include <FL/x.H>

class nsFltkScreen : public nsIScreen
{
public:
  explicit nsFltkScreen(int aIndex) : mIndex(aIndex) {}
  virtual ~nsFltkScreen() {}

  NS_DECL_ISUPPORTS

  NS_IMETHOD GetRect(PRInt32* aLeft, PRInt32* aTop,
                     PRInt32* aWidth, PRInt32* aHeight)
  {
    Fl::screen_xywh(*aLeft, *aTop, *aWidth, *aHeight, mIndex);
    return NS_OK;
  }

  NS_IMETHOD GetAvailRect(PRInt32* aLeft, PRInt32* aTop,
                          PRInt32* aWidth, PRInt32* aHeight)
  {
    Fl::screen_work_area(*aLeft, *aTop, *aWidth, *aHeight, mIndex);
    return NS_OK;
  }

  NS_IMETHOD GetPixelDepth(PRInt32* aDepth)
  {
    fl_open_display();
    *aDepth = fl_visual->depth;
    return NS_OK;
  }

  NS_IMETHOD GetColorDepth(PRInt32* aDepth) { return GetPixelDepth(aDepth); }

private:
  int mIndex;
};

NS_IMPL_ISUPPORTS1(nsFltkScreen, nsIScreen)

class nsFltkScreenManager : public nsIScreenManager
{
public:
  virtual ~nsFltkScreenManager() {}

  NS_DECL_ISUPPORTS

  NS_IMETHOD GetPrimaryScreen(nsIScreen** aScreen)
  {
    return MakeScreen(0, aScreen);
  }

  NS_IMETHOD ScreenForRect(PRInt32 aLeft, PRInt32 aTop,
                           PRInt32 aWidth, PRInt32 aHeight, nsIScreen** aScreen)
  {
    return MakeScreen(Fl::screen_num(aLeft, aTop, aWidth, aHeight), aScreen);
  }

  NS_IMETHOD GetNumberOfScreens(PRUint32* aCount)
  {
    *aCount = Fl::screen_count();
    return NS_OK;
  }

private:
  static nsresult MakeScreen(int aIndex, nsIScreen** aScreen)
  {
    NS_ENSURE_ARG_POINTER(aScreen);
    *aScreen = new nsFltkScreen(aIndex);
    NS_ENSURE_TRUE(*aScreen, NS_ERROR_OUT_OF_MEMORY);
    NS_ADDREF(*aScreen);
    return NS_OK;
  }
};

NS_IMPL_ISUPPORTS1(nsFltkScreenManager, nsIScreenManager)
NS_GENERIC_FACTORY_CONSTRUCTOR(nsFltkScreenManager)

NS_IMETHODIMP CreateFltkDeviceContext(nsISupports*, REFNSIID, void**);
NS_IMETHODIMP CreateFltkDrawingSurface(nsISupports*, REFNSIID, void**);
NS_IMETHODIMP CreateFltkRenderingContext(nsISupports*, REFNSIID, void**);
NS_IMETHODIMP CreateFltkRegion(nsISupports*, REFNSIID, void**);
NS_IMETHODIMP CreateFltkFontMetrics(nsISupports*, REFNSIID, void**);

NS_IMETHODIMP CreateFltkImage(nsISupports*, REFNSIID, void**);

NS_GENERIC_FACTORY_CONSTRUCTOR(nsBlender)
NS_GENERIC_FACTORY_CONSTRUCTOR(gfxImageFrame)

#ifdef USE_POSTSCRIPT
NS_GENERIC_FACTORY_CONSTRUCTOR(nsDeviceContextSpecFactoryXlib)
NS_GENERIC_FACTORY_CONSTRUCTOR(nsDeviceContextSpecXlib)
NS_GENERIC_FACTORY_CONSTRUCTOR(nsPrinterEnumeratorXlib)
NS_GENERIC_FACTORY_CONSTRUCTOR_INIT(nsPrintOptions, Init)
NS_GENERIC_FACTORY_CONSTRUCTOR_INIT(nsPrintSession, Init)
#endif

static const nsModuleComponentInfo kComponents[] = {
#ifdef USE_POSTSCRIPT
  { "Unix Print Device Context Spec", NS_DEVICE_CONTEXT_SPEC_CID,
    "@mozilla.org/gfx/devicecontextspec;1", nsDeviceContextSpecXlibConstructor },
  { "Unix Print Device Context Spec Factory", NS_DEVICE_CONTEXT_SPEC_FACTORY_CID,
    "@mozilla.org/gfx/devicecontextspecfactory;1", nsDeviceContextSpecFactoryXlibConstructor },
  { "Unix Printer Enumerator", NS_PRINTER_ENUMERATOR_CID,
    "@mozilla.org/gfx/printerenumerator;1", nsPrinterEnumeratorXlibConstructor },
  { "Print Settings Service", NS_PRINTSETTINGSSERVICE_CID,
    "@mozilla.org/gfx/printsettings-service;1", nsPrintOptionsConstructor },
  { "Print Session", NS_PRINTSESSION_CID,
    "@mozilla.org/gfx/printsession;1", nsPrintSessionConstructor },
#endif
  { "FLTK Image", NS_IMAGE_CID, "@mozilla.org/gfx/image;1", CreateFltkImage },
  { "FLTK Image Frame", GFX_IMAGEFRAME_CID, "@mozilla.org/gfx/image/frame;2", gfxImageFrameConstructor },
  { "FLTK Blender", NS_BLENDER_CID, "@mozilla.org/gfx/blender;1", nsBlenderConstructor },
  { "FLTK Drawing Surface", NS_FLTKDRAWINGSURFACE_CID,
    "@mozilla.org/gfx/drawingsurface/fltk;1", CreateFltkDrawingSurface },
  { "FLTK Device Context", NS_DEVICE_CONTEXT_CID,
    "@mozilla.org/gfx/devicecontext;1", CreateFltkDeviceContext },
  { "FLTK Rendering Context", NS_RENDERING_CONTEXT_CID,
    "@mozilla.org/gfx/renderingcontext;1", CreateFltkRenderingContext },
  { "FLTK Region", NS_REGION_CID,
    "@mozilla.org/gfx/region/fltk;1", CreateFltkRegion },
  { "FLTK Font Metrics", NS_FONT_METRICS_CID,
    "@mozilla.org/gfx/fontmetrics;1", CreateFltkFontMetrics },
  { "FLTK Screen Manager", NS_SCREENMANAGER_CID,
    "@mozilla.org/gfx/screenmanager;1", nsFltkScreenManagerConstructor }
};

NS_IMPL_NSGETMODULE(nsGfxFltkModule, kComponents)
