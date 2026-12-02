/* SPDX-License-Identifier: MPL-1.1 */

#include "nsCOMPtr.h"
#include "nsDeviceContext.h"

#ifdef USE_POSTSCRIPT
#include "nsGfxPSCID.h"
#include "nsIDeviceContextPS.h"
#endif
#include "nsFont.h"
#include "nsIFltkPaintTarget.h"
#include "nsIFontMetrics.h"
#include "nsIGenericFactory.h"
#include "nsIPrefBranch.h"
#include "nsIScreenManager.h"
#include "nsServiceManagerUtils.h"
#include "nsString.h"

#include <FL/Fl.H>
#include <cairo.h>
#include <math.h>

namespace {

const nsCID kSurfaceCID = NS_FLTKDRAWINGSURFACE_CID;

class nsFltkDeviceContext : public DeviceContextImpl
{
public:
  virtual ~nsFltkDeviceContext() {}
  NS_IMETHOD Init(nsNativeWidget aWidget);
  NS_IMETHOD CreateRenderingContext(nsIRenderingContext*& aContext);
  NS_IMETHOD SupportsNativeWidgets(PRBool& aSupports) { aSupports = PR_TRUE; return NS_OK; }
  NS_IMETHOD GetScrollBarDimensions(float& aWidth, float& aHeight) const
  {
    aWidth = aHeight = 16 * DevUnitsToAppUnits();
    return NS_OK;
  }
  NS_IMETHOD GetSystemFont(nsSystemFontID, nsFont* aFont) const
  {
    *aFont = nsFont("sans-serif", NS_FONT_STYLE_NORMAL, NS_FONT_VARIANT_NORMAL,
                    NS_FONT_WEIGHT_NORMAL, NS_FONT_DECORATION_NONE,
                    NSToCoordRound(13 * DevUnitsToAppUnits()));
    return NS_OK;
  }
  NS_IMETHOD CheckFontExistence(const nsString&) { return NS_ERROR_NOT_IMPLEMENTED; }
  NS_IMETHOD GetDeviceSurfaceDimensions(PRInt32& aWidth, PRInt32& aHeight)
  {
    nsRect rect;
    nsresult rv = GetRect(rect);
    NS_ENSURE_SUCCESS(rv, rv);
    aWidth = rect.width;
    aHeight = rect.height;
    return NS_OK;
  }
  NS_IMETHOD GetRect(nsRect& aRect) { return ScreenRect(aRect, false); }
  NS_IMETHOD GetClientRect(nsRect& aRect) { return ScreenRect(aRect, true); }
  NS_IMETHOD GetDeviceContextFor(nsIDeviceContextSpec* aSpec, nsIDeviceContext*& aContext);
  NS_IMETHOD BeginDocument(PRUnichar*, PRUnichar*, PRInt32, PRInt32)
  {
    return NS_ERROR_NOT_IMPLEMENTED;
  }
  NS_IMETHOD EndDocument() { return NS_ERROR_NOT_IMPLEMENTED; }
  NS_IMETHOD BeginPage() { return NS_ERROR_NOT_IMPLEMENTED; }
  NS_IMETHOD EndPage() { return NS_ERROR_NOT_IMPLEMENTED; }

private:
  nsresult ScreenRect(nsRect& aRect, bool aWorkArea);
};

NS_GENERIC_FACTORY_CONSTRUCTOR(nsFltkDeviceContext)

NS_IMETHODIMP
nsFltkDeviceContext::Init(nsNativeWidget aWidget)
{
  PRInt32 preference = -1;
  nsCOMPtr<nsIPrefBranch> prefs = do_GetService("@mozilla.org/preferences-service;1");
  if (prefs)
    prefs->GetIntPref("layout.css.dpi", &preference);

  float dpi = 96.0f;
  if (preference > 0) {
    dpi = static_cast<float>(preference);
  } else {
    float horizontal = 0, vertical = 0;
    Fl::screen_dpi(horizontal, vertical);
    if (horizontal > 0 && (preference == 0 || horizontal > dpi))
      dpi = horizontal;
  }
  // Gecko layout assumes a device pixel maps to at least one integral twip.
  const PRInt32 twipsPerPixel = NSToIntRound(static_cast<float>(NSIntPointsToTwips(72)) / dpi);
  mPixelsToTwips = static_cast<float>(PR_MAX(1, twipsPerPixel));
  mTwipsToPixels = 1.0f / mPixelsToTwips;
  SetDevUnitsToAppUnits(mPixelsToTwips);
  SetAppUnitsToDevUnits(mTwipsToPixels);
  return DeviceContextImpl::Init(aWidget);
}

NS_IMETHODIMP
nsFltkDeviceContext::CreateRenderingContext(nsIRenderingContext*& aContext)
{
  aContext = nsnull;
  nsresult rv;
  nsCOMPtr<nsIFltkDrawingSurface> surface = do_CreateInstance(kSurfaceCID, &rv);
  NS_ENSURE_SUCCESS(rv, rv);
  rv = surface->Init(1, 1, PR_TRUE);
  NS_ENSURE_SUCCESS(rv, rv);
  return DeviceContextImpl::CreateRenderingContext(surface, aContext);
}

NS_IMETHODIMP
nsFltkDeviceContext::GetDeviceContextFor(nsIDeviceContextSpec* aSpec,
                                        nsIDeviceContext*& aContext)
{
  aContext = nsnull;
#ifdef USE_POSTSCRIPT
  NS_ENSURE_ARG_POINTER(aSpec);
  static NS_DEFINE_CID(kPostScriptCID, NS_DEVICECONTEXTPS_CID);
  nsresult rv;
  nsCOMPtr<nsIDeviceContextPS> printer = do_CreateInstance(kPostScriptCID, &rv);
  NS_ENSURE_SUCCESS(rv, NS_ERROR_GFX_COULD_NOT_LOAD_PRINT_MODULE);
  rv = printer->SetSpec(aSpec);
  NS_ENSURE_SUCCESS(rv, rv);
  rv = printer->InitDeviceContextPS(nsnull, this);
  NS_ENSURE_SUCCESS(rv, rv);
  return CallQueryInterface(printer, &aContext);
#else
  return NS_ERROR_NOT_IMPLEMENTED;
#endif
}

nsresult
nsFltkDeviceContext::ScreenRect(nsRect& aRect, bool aWorkArea)
{
  nsresult rv;
  nsCOMPtr<nsIScreenManager> manager = do_GetService("@mozilla.org/gfx/screenmanager;1", &rv);
  NS_ENSURE_SUCCESS(rv, rv);
  nsCOMPtr<nsIScreen> screen;
  rv = manager->GetPrimaryScreen(getter_AddRefs(screen));
  NS_ENSURE_SUCCESS(rv, rv);
  rv = aWorkArea ? screen->GetAvailRect(&aRect.x, &aRect.y, &aRect.width, &aRect.height)
                 : screen->GetRect(&aRect.x, &aRect.y, &aRect.width, &aRect.height);
  NS_ENSURE_SUCCESS(rv, rv);
  aRect.ScaleRoundOut(DevUnitsToAppUnits());
  return NS_OK;
}

class nsFltkFontMetrics : public nsIFontMetrics
{
public:
  nsFltkFontMetrics() : mFace(nsnull), mDevice(nsnull), mScale(1) {}
  virtual ~nsFltkFontMetrics()
  {
    if (mFace)
      cairo_font_face_destroy(mFace);
    if (mDevice)
      mDevice->FontMetricsDeleted(this);
  }

  NS_DECL_ISUPPORTS
  NS_IMETHOD Init(const nsFont& aFont, nsIAtom* aLangGroup, nsIDeviceContext* aDevice);
  NS_IMETHOD Destroy() { mDevice = nsnull; return NS_OK; }
  NS_IMETHOD GetXHeight(nscoord& aValue) { return Metric(mXHeight, aValue); }
  NS_IMETHOD GetSuperscriptOffset(nscoord& aValue) { return Metric(mXHeight, aValue); }
  NS_IMETHOD GetSubscriptOffset(nscoord& aValue) { return Metric(mXHeight / 2, aValue); }
  NS_IMETHOD GetStrikeout(nscoord& aOffset, nscoord& aSize)
  {
    Metric(mXHeight / 2, aOffset);
    return Metric(1, aSize);
  }
  NS_IMETHOD GetUnderline(nscoord& aOffset, nscoord& aSize)
  {
    Metric(-1, aOffset);
    return Metric(1, aSize);
  }
  NS_IMETHOD GetHeight(nscoord& aValue) { return Metric(mExtents.height, aValue); }
  NS_IMETHOD GetInternalLeading(nscoord& aValue) { aValue = 0; return NS_OK; }
  NS_IMETHOD GetExternalLeading(nscoord& aValue)
  {
    double leading = mExtents.height - mExtents.ascent - mExtents.descent;
    return Metric(leading > 0 ? leading : 0, aValue);
  }
  NS_IMETHOD GetLeading(nscoord& aValue) { return GetExternalLeading(aValue); }
  NS_IMETHOD GetNormalLineHeight(nscoord& aValue) { return GetHeight(aValue); }
  NS_IMETHOD GetEmHeight(nscoord& aValue) { aValue = mFont.size; return NS_OK; }
  NS_IMETHOD GetEmAscent(nscoord& aValue) { return GetMaxAscent(aValue); }
  NS_IMETHOD GetEmDescent(nscoord& aValue) { return GetMaxDescent(aValue); }
  NS_IMETHOD GetMaxHeight(nscoord& aValue)
  {
    return Metric(mExtents.ascent + mExtents.descent, aValue);
  }
  NS_IMETHOD GetMaxAscent(nscoord& aValue) { return Metric(mExtents.ascent, aValue); }
  NS_IMETHOD GetMaxDescent(nscoord& aValue) { return Metric(mExtents.descent, aValue); }
  NS_IMETHOD GetMaxAdvance(nscoord& aValue)
  {
    return Metric(mExtents.max_x_advance, aValue);
  }
  NS_IMETHOD GetLangGroup(nsIAtom** aResult)
  {
    *aResult = mLangGroup;
    NS_IF_ADDREF(*aResult);
    return NS_OK;
  }
  NS_IMETHOD GetFontHandle(nsFontHandle& aHandle) { aHandle = mFace; return NS_OK; }
  NS_IMETHOD GetAveCharWidth(nscoord& aValue) { return Metric(mAveWidth, aValue); }
  NS_IMETHOD GetSpaceWidth(nscoord& aValue) { return Metric(mSpaceWidth, aValue); }

private:
  nsresult Metric(double aPixels, nscoord& aValue)
  {
    aValue = NSToCoordRound(aPixels * mScale);
    return NS_OK;
  }

  cairo_font_face_t* mFace;
  nsIDeviceContext* mDevice; // owned by the caller's font cache
  nsCOMPtr<nsIAtom> mLangGroup;
  double mScale, mXHeight, mAveWidth, mSpaceWidth;
  cairo_font_extents_t mExtents;
};

NS_IMPL_ISUPPORTS1(nsFltkFontMetrics, nsIFontMetrics)
NS_GENERIC_FACTORY_CONSTRUCTOR(nsFltkFontMetrics)

NS_IMETHODIMP
nsFltkFontMetrics::Init(const nsFont& aFont, nsIAtom* aLangGroup, nsIDeviceContext* aDevice)
{
  NS_ENSURE_STATE(!mFace);
  nsAutoString family;
  aFont.GetFirstFamily(family);
  if (family.IsEmpty())
    family.AssignLiteral("sans-serif");

  cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 1, 1);
  cairo_t* cairo = cairo_create(surface);
  cairo_surface_destroy(surface);
  cairo_font_slant_t slant = CAIRO_FONT_SLANT_NORMAL;
  if (aFont.style == NS_FONT_STYLE_ITALIC)
    slant = CAIRO_FONT_SLANT_ITALIC;
  else if (aFont.style == NS_FONT_STYLE_OBLIQUE)
    slant = CAIRO_FONT_SLANT_OBLIQUE;
  cairo_select_font_face(cairo, NS_ConvertUTF16toUTF8(family).get(), slant,
                        aFont.weight >= NS_FONT_WEIGHT_BOLD ? CAIRO_FONT_WEIGHT_BOLD
                                                           : CAIRO_FONT_WEIGHT_NORMAL);
  double pixels = aFont.size * aDevice->AppUnitsToDevUnits();
  cairo_set_font_size(cairo, pixels > 0 ? pixels : 1);
  cairo_font_extents(cairo, &mExtents);
  cairo_text_extents_t text;
  cairo_text_extents(cairo, "x", &text);
  mXHeight = text.height;
  mAveWidth = text.x_advance;
  cairo_text_extents(cairo, " ", &text);
  mSpaceWidth = text.x_advance;
  if (cairo_status(cairo) != CAIRO_STATUS_SUCCESS) {
    cairo_destroy(cairo);
    return NS_ERROR_FAILURE;
  }
  mFace = cairo_font_face_reference(cairo_get_font_face(cairo));
  cairo_destroy(cairo);
  mFont = aFont;
  mLangGroup = aLangGroup;
  mDevice = aDevice;
  mScale = aDevice->DevUnitsToAppUnits();
  return NS_OK;
}

} // namespace

NS_IMETHODIMP
CreateFltkDeviceContext(nsISupports* aOuter, REFNSIID aIID, void** aResult)
{
  return nsFltkDeviceContextConstructor(aOuter, aIID, aResult);
}

NS_IMETHODIMP
CreateFltkFontMetrics(nsISupports* aOuter, REFNSIID aIID, void** aResult)
{
  return nsFltkFontMetricsConstructor(aOuter, aIID, aResult);
}
