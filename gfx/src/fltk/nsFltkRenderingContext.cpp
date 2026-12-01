/* SPDX-License-Identifier: MPL-1.1 */

#include "nsCOMPtr.h"
#include "nsComponentManagerUtils.h"
#include "nsIDeviceContext.h"
#include "nsIFltkPaintTarget.h"
#include "nsIFontMetrics.h"
#include "nsIWidget.h"
#include "nsString.h"
#include "nsIGenericFactory.h"
#include "nsRegionImpl.h"
#include "nsRenderingContextImpl.h"
#include "nsTransform2D.h"

#include <cairo.h>
#include <math.h>
#include <vector>

namespace {

class nsFltkRegion : public nsRegionImpl
{
public:
  virtual ~nsFltkRegion() {}
  NS_DECL_ISUPPORTS
};

NS_IMPL_ISUPPORTS1(nsFltkRegion, nsIRegion)
NS_GENERIC_FACTORY_CONSTRUCTOR_INIT(nsFltkRegion, Init)

const nsCID kSurfaceCID = NS_FLTKDRAWINGSURFACE_CID;
const double kRadians = 0.017453292519943295;

class nsFltkRenderingContext : public nsRenderingContextImpl
{
public:
  nsFltkRenderingContext() : mCairo(nsnull)
  {
    mTranMatrix = &mState.transform;
  }

  virtual ~nsFltkRenderingContext()
  {
    if (mCairo)
      cairo_destroy(mCairo);
  }

  NS_DECL_ISUPPORTS
  NS_IMETHOD Init(nsIDeviceContext* aContext, nsIWidget* aWidget);
  NS_IMETHOD Init(nsIDeviceContext* aContext, nsIDrawingSurface* aSurface);
  NS_IMETHOD Reset();
  NS_IMETHOD GetDeviceContext(nsIDeviceContext*& aContext)
  {
    aContext = mDevice;
    NS_IF_ADDREF(aContext);
    return NS_OK;
  }

  NS_IMETHOD LockDrawingSurface(PRInt32 aX, PRInt32 aY, PRUint32 aWidth,
                                 PRUint32 aHeight, void** aBits, PRInt32* aStride,
                                 PRInt32* aWidthBytes, PRUint32 aFlags)
  {
    NS_ENSURE_STATE(mSurface);
    return mSurface->Lock(aX, aY, aWidth, aHeight, aBits, aStride, aWidthBytes, aFlags);
  }
  NS_IMETHOD UnlockDrawingSurface()
  {
    NS_ENSURE_STATE(mSurface);
    return mSurface->Unlock();
  }
  NS_IMETHOD SelectOffScreenDrawingSurface(nsIDrawingSurface* aSurface);
  NS_IMETHOD GetDrawingSurface(nsIDrawingSurface** aSurface)
  {
    *aSurface = mSurface;
    return NS_OK;
  }
  NS_IMETHOD GetHints(PRUint32& aHints) { aHints = 0; return NS_OK; }
  NS_IMETHOD UseBackbuffer(PRBool* aUse) { *aUse = PR_FALSE; return NS_OK; }
  NS_IMETHOD PushState() { mStack.push_back(mState); return NS_OK; }
  NS_IMETHOD PopState();

  NS_IMETHOD IsVisibleRect(const nsRect& aRect, PRBool& aVisible)
  {
    nsRegion overlap;
    overlap.And(mState.clip, DeviceRect(aRect));
    aVisible = !overlap.IsEmpty();
    return NS_OK;
  }
  NS_IMETHOD SetClipRect(const nsRect& aRect, nsClipCombine aCombine);
  NS_IMETHOD GetClipRect(nsRect& aRect, PRBool& aHasLocalClip)
  {
    aRect = mState.clip.GetBounds();
    aHasLocalClip = mState.hasLocalClip;
    return NS_OK;
  }
  NS_IMETHOD SetClipRegion(const nsIRegion& aRegion, nsClipCombine aCombine);
  NS_IMETHOD CopyClipRegion(nsIRegion& aRegion);
  NS_IMETHOD GetClipRegion(nsIRegion** aRegion);

  NS_IMETHOD SetLineStyle(nsLineStyle aLineStyle)
  {
    mState.lineStyle = aLineStyle;
    return NS_OK;
  }
  NS_IMETHOD GetLineStyle(nsLineStyle& aLineStyle)
  {
    aLineStyle = mState.lineStyle;
    return NS_OK;
  }
  NS_IMETHOD SetColor(nscolor aColor) { mState.color = aColor; return NS_OK; }
  NS_IMETHOD GetColor(nscolor& aColor) const { aColor = mState.color; return NS_OK; }
  NS_IMETHOD SetFont(const nsFont& aFont, nsIAtom* aLangGroup);
  NS_IMETHOD SetFont(nsIFontMetrics* aFont) { mState.font = aFont; return NS_OK; }
  NS_IMETHOD GetFontMetrics(nsIFontMetrics*& aFont)
  {
    aFont = mState.font;
    NS_IF_ADDREF(aFont);
    return NS_OK;
  }

  NS_IMETHOD Translate(nscoord aX, nscoord aY)
  {
    mTranMatrix->AddTranslation(aX, aY);
    return NS_OK;
  }
  NS_IMETHOD Scale(float aSX, float aSY)
  {
    mTranMatrix->AddScale(aSX, aSY);
    return NS_OK;
  }
  NS_IMETHOD GetCurrentTransform(nsTransform2D*& aTransform)
  {
    aTransform = mTranMatrix;
    return NS_OK;
  }

  NS_IMETHOD CreateDrawingSurface(const nsRect& aBounds, PRUint32,
                                  nsIDrawingSurface*& aSurface);
  NS_IMETHOD DestroyDrawingSurface(nsIDrawingSurface* aSurface)
  {
    NS_IF_RELEASE(aSurface);
    return NS_OK;
  }

  NS_IMETHOD DrawLine(nscoord aX0, nscoord aY0, nscoord aX1, nscoord aY1);
  NS_IMETHOD DrawPolyline(const nsPoint* aPoints, PRInt32 aCount)
  {
    return DrawPath(aPoints, aCount, false, false);
  }
  NS_IMETHOD DrawPolygon(const nsPoint* aPoints, PRInt32 aCount)
  {
    return DrawPath(aPoints, aCount, true, false);
  }
  NS_IMETHOD FillPolygon(const nsPoint* aPoints, PRInt32 aCount)
  {
    return DrawPath(aPoints, aCount, true, true);
  }

  NS_IMETHOD DrawRect(const nsRect& aRect);
  NS_IMETHOD DrawRect(nscoord aX, nscoord aY, nscoord aW, nscoord aH)
  {
    return DrawRect(nsRect(aX, aY, aW, aH));
  }
  NS_IMETHOD FillRect(const nsRect& aRect);
  NS_IMETHOD FillRect(nscoord aX, nscoord aY, nscoord aW, nscoord aH)
  {
    return FillRect(nsRect(aX, aY, aW, aH));
  }
  NS_IMETHOD InvertRect(const nsRect& aRect);
  NS_IMETHOD InvertRect(nscoord aX, nscoord aY, nscoord aW, nscoord aH)
  {
    return InvertRect(nsRect(aX, aY, aW, aH));
  }

  NS_IMETHOD DrawEllipse(const nsRect& aRect) { return DrawArc(aRect, 0, 360); }
  NS_IMETHOD DrawEllipse(nscoord aX, nscoord aY, nscoord aW, nscoord aH)
  {
    return DrawEllipse(nsRect(aX, aY, aW, aH));
  }
  NS_IMETHOD FillEllipse(const nsRect& aRect) { return FillArc(aRect, 0, 360); }
  NS_IMETHOD FillEllipse(nscoord aX, nscoord aY, nscoord aW, nscoord aH)
  {
    return FillEllipse(nsRect(aX, aY, aW, aH));
  }
  NS_IMETHOD DrawArc(const nsRect& aRect, float aStart, float aEnd)
  {
    return Arc(aRect, aStart, aEnd, false);
  }
  NS_IMETHOD DrawArc(nscoord aX, nscoord aY, nscoord aW, nscoord aH,
                     float aStart, float aEnd)
  {
    return DrawArc(nsRect(aX, aY, aW, aH), aStart, aEnd);
  }
  NS_IMETHOD FillArc(const nsRect& aRect, float aStart, float aEnd)
  {
    return Arc(aRect, aStart, aEnd, true);
  }
  NS_IMETHOD FillArc(nscoord aX, nscoord aY, nscoord aW, nscoord aH,
                     float aStart, float aEnd)
  {
    return FillArc(nsRect(aX, aY, aW, aH), aStart, aEnd);
  }

  NS_IMETHOD GetWidth(char aChar, nscoord& aWidth)
  {
    return nsRenderingContextImpl::GetWidth(&aChar, 1, aWidth);
  }
  NS_IMETHOD GetWidth(PRUnichar aChar, nscoord& aWidth, PRInt32* aFontID)
  {
    return nsRenderingContextImpl::GetWidth(&aChar, 1, aWidth, aFontID);
  }

  virtual PRInt32 GetMaxStringLength() { return 4096; }
  NS_IMETHOD GetWidthInternal(const char* aText, PRUint32 aLength, nscoord& aWidth);
  NS_IMETHOD GetWidthInternal(const PRUnichar* aText, PRUint32 aLength,
                              nscoord& aWidth, PRInt32* aFontID);
  NS_IMETHOD GetTextDimensionsInternal(const char* aText, PRUint32 aLength,
                                       nsTextDimensions& aDimensions);
  NS_IMETHOD GetTextDimensionsInternal(const PRUnichar* aText, PRUint32 aLength,
                                       nsTextDimensions& aDimensions, PRInt32* aFontID);
  NS_IMETHOD DrawStringInternal(const char* aText, PRUint32 aLength,
                                 nscoord aX, nscoord aY, const nscoord* aSpacing);
  NS_IMETHOD DrawStringInternal(const PRUnichar* aText, PRUint32 aLength,
                                 nscoord aX, nscoord aY, PRInt32 aFontID,
                                 const nscoord* aSpacing);

  NS_IMETHOD CopyOffScreenBits(nsIDrawingSurface* aSource, PRInt32 aX, PRInt32 aY,
                               const nsRect& aDest, PRUint32 aFlags);
  NS_IMETHOD RetrieveCurrentNativeGraphicData(void** aData)
  {
    *aData = mCairo;
    return mCairo ? NS_OK : NS_ERROR_NOT_INITIALIZED;
  }

private:
  struct State {
    State() : color(NS_RGB(0, 0, 0)), lineStyle(nsLineStyle_kSolid), hasLocalClip(false) {}
    nsTransform2D transform;
    nsRegion clip;
    nsCOMPtr<nsIFontMetrics> font;
    nscolor color;
    nsLineStyle lineStyle;
    bool hasLocalClip;
  };

  nsRect DeviceRect(const nsRect& aRect);
  nsRect SurfaceBounds();
  void ApplyClip(cairo_t* aCairo);
  void CombineClip(const nsRegion& aRegion, nsClipCombine aCombine);
  void BeginPath();
  nsresult BeginText();
  nsresult MeasureText(const PRUnichar* aText, PRUint32 aLength,
                       cairo_text_extents_t& aExtents);
  void Stroke();
  nsresult DrawPath(const nsPoint* aPoints, PRInt32 aCount, bool aClose, bool aFill);
  nsresult Arc(const nsRect& aRect, float aStart, float aEnd, bool aFill);

  nsCOMPtr<nsIDeviceContext> mDevice;
  nsCOMPtr<nsIFltkDrawingSurface> mPrimarySurface, mSurface;
  cairo_t* mCairo;
  State mState;
  std::vector<State> mStack;
};

NS_IMPL_ISUPPORTS1(nsFltkRenderingContext, nsIRenderingContext)
NS_GENERIC_FACTORY_CONSTRUCTOR(nsFltkRenderingContext)

NS_IMETHODIMP
nsFltkRenderingContext::Init(nsIDeviceContext* aContext, nsIWidget* aWidget)
{
  nsCOMPtr<nsIFltkPaintTarget> target = do_QueryInterface(aWidget);
  NS_ENSURE_TRUE(target, NS_ERROR_NO_INTERFACE);
  nsCOMPtr<nsIFltkDrawingSurface> surface;
  nsresult rv = target->GetFltkDrawingSurface(getter_AddRefs(surface));
  NS_ENSURE_SUCCESS(rv, rv);
  return Init(aContext, surface);
}

NS_IMETHODIMP
nsFltkRenderingContext::Init(nsIDeviceContext* aContext, nsIDrawingSurface* aSurface)
{
  NS_ENSURE_ARG_POINTER(aContext);
  NS_ENSURE_STATE(!mPrimarySurface);
  nsCOMPtr<nsIFltkDrawingSurface> surface = do_QueryInterface(aSurface);
  NS_ENSURE_TRUE(surface, NS_ERROR_NO_INTERFACE);
  nsresult rv = SelectOffScreenDrawingSurface(surface);
  NS_ENSURE_SUCCESS(rv, rv);
  mPrimarySurface = surface;
  mDevice = aContext;
  return Reset();
}

NS_IMETHODIMP
nsFltkRenderingContext::Reset()
{
  NS_ENSURE_STATE(mCairo && mDevice);
  mStack.clear();
  mState = State();
  float scale = mDevice->AppUnitsToDevUnits();
  mTranMatrix->AddScale(scale, scale);
  mState.clip = SurfaceBounds();
  ApplyClip(mCairo);
  return NS_OK;
}

NS_IMETHODIMP
nsFltkRenderingContext::SelectOffScreenDrawingSurface(nsIDrawingSurface* aSurface)
{
  nsCOMPtr<nsIFltkDrawingSurface> surface;
  if (aSurface)
    surface = do_QueryInterface(aSurface);
  else
    surface = mPrimarySurface;
  NS_ENSURE_TRUE(surface && surface->CairoSurface(), NS_ERROR_INVALID_ARG);

  cairo_t* context = cairo_create(surface->CairoSurface());
  if (cairo_status(context) != CAIRO_STATUS_SUCCESS) {
    cairo_destroy(context);
    return NS_ERROR_FAILURE;
  }
  if (mCairo)
    cairo_destroy(mCairo);
  mCairo = context;
  mSurface = surface;
  if (!mState.hasLocalClip)
    mState.clip = SurfaceBounds();
  ApplyClip(mCairo);
  return NS_OK;
}

nsRect
nsFltkRenderingContext::SurfaceBounds()
{
  PRUint32 width = 0, height = 0;
  if (mSurface)
    mSurface->GetDimensions(&width, &height);
  return nsRect(0, 0, width, height);
}

nsRect
nsFltkRenderingContext::DeviceRect(const nsRect& aRect)
{
  nsRect rect(aRect);
  mTranMatrix->TransformCoord(&rect.x, &rect.y, &rect.width, &rect.height);
  return rect;
}

void
nsFltkRenderingContext::ApplyClip(cairo_t* aCairo)
{
  cairo_reset_clip(aCairo);
  cairo_new_path(aCairo);
  nsRegionRectIterator rects(mState.clip);
  while (const nsRect* rect = rects.Next())
    cairo_rectangle(aCairo, rect->x, rect->y, rect->width, rect->height);
  cairo_clip(aCairo);
}

void
nsFltkRenderingContext::CombineClip(const nsRegion& aRegion, nsClipCombine aCombine)
{
  switch (aCombine) {
    case nsClipCombine_kIntersect: mState.clip.And(mState.clip, aRegion); break;
    case nsClipCombine_kUnion:     mState.clip.Or(mState.clip, aRegion); break;
    case nsClipCombine_kSubtract:  mState.clip.Sub(mState.clip, aRegion); break;
    case nsClipCombine_kReplace:   mState.clip = aRegion; break;
  }
  mState.hasLocalClip = true;
  ApplyClip(mCairo);
}

NS_IMETHODIMP
nsFltkRenderingContext::SetClipRect(const nsRect& aRect, nsClipCombine aCombine)
{
  NS_ENSURE_STATE(mCairo);
  nsRegion region(DeviceRect(aRect));
  CombineClip(region, aCombine);
  return NS_OK;
}

NS_IMETHODIMP
nsFltkRenderingContext::SetClipRegion(const nsIRegion& aRegion, nsClipCombine aCombine)
{
  NS_ENSURE_STATE(mCairo);
  nsIRegion& input = const_cast<nsIRegion&>(aRegion);
  nsRegionRectSet* rects = nsnull;
  nsresult rv = input.GetRects(&rects);
  NS_ENSURE_SUCCESS(rv, rv);

  nsRegion region;
  if (rects) {
    for (PRUint32 i = 0; i < rects->mNumRects; ++i) {
      const nsRegionRect& rect = rects->mRects[i];
      region.Or(region, nsRect(rect.x, rect.y, rect.width, rect.height));
    }
    input.FreeRects(rects);
  }
  CombineClip(region, aCombine);
  return NS_OK;
}

NS_IMETHODIMP
nsFltkRenderingContext::CopyClipRegion(nsIRegion& aRegion)
{
  aRegion.SetTo(0, 0, 0, 0);
  nsRegionRectIterator rects(mState.clip);
  while (const nsRect* rect = rects.Next())
    aRegion.Union(rect->x, rect->y, rect->width, rect->height);
  return NS_OK;
}

NS_IMETHODIMP
nsFltkRenderingContext::GetClipRegion(nsIRegion** aRegion)
{
  nsCOMPtr<nsIRegion> region = new nsFltkRegion();
  NS_ENSURE_TRUE(region, NS_ERROR_OUT_OF_MEMORY);
  nsresult rv = region->Init();
  NS_ENSURE_SUCCESS(rv, rv);
  CopyClipRegion(*region);
  NS_ADDREF(*aRegion = region);
  return NS_OK;
}

NS_IMETHODIMP
nsFltkRenderingContext::PopState()
{
  NS_ENSURE_STATE(mCairo && !mStack.empty());
  mState = mStack.back();
  mStack.pop_back();
  ApplyClip(mCairo);
  return NS_OK;
}

NS_IMETHODIMP
nsFltkRenderingContext::SetFont(const nsFont& aFont, nsIAtom* aLangGroup)
{
  NS_ENSURE_STATE(mDevice);
  return mDevice->GetMetricsFor(aFont, aLangGroup, *getter_AddRefs(mState.font));
}

NS_IMETHODIMP
nsFltkRenderingContext::CreateDrawingSurface(const nsRect& aBounds, PRUint32,
                                               nsIDrawingSurface*& aSurface)
{
  aSurface = nsnull;
  nsresult rv;
  nsCOMPtr<nsIFltkDrawingSurface> surface = do_CreateInstance(kSurfaceCID, &rv);
  NS_ENSURE_SUCCESS(rv, rv);
  rv = surface->Init(aBounds.width, aBounds.height, PR_TRUE);
  NS_ENSURE_SUCCESS(rv, rv);
  NS_ADDREF(aSurface = surface);
  return NS_OK;
}

void
nsFltkRenderingContext::BeginPath()
{
  cairo_new_path(mCairo);
  cairo_set_source_rgba(mCairo, NS_GET_R(mState.color) / 255.0,
                        NS_GET_G(mState.color) / 255.0,
                        NS_GET_B(mState.color) / 255.0,
                        NS_GET_A(mState.color) / 255.0);
}

void
nsFltkRenderingContext::Stroke()
{
  if (mState.lineStyle == nsLineStyle_kNone)
    return;
  double dash[] = { mState.lineStyle == nsLineStyle_kDashed ? 4.0 : 1.0, 2.0 };
  cairo_set_dash(mCairo, dash, mState.lineStyle == nsLineStyle_kSolid ? 0 : 2, 0);
  cairo_set_line_width(mCairo, 1);
  cairo_stroke(mCairo);
}

NS_IMETHODIMP
nsFltkRenderingContext::DrawRect(const nsRect& aRect)
{
  NS_ENSURE_STATE(mCairo);
  nsRect rect = DeviceRect(aRect);
  if (rect.IsEmpty())
    return NS_OK;
  BeginPath();
  cairo_rectangle(mCairo, rect.x + 0.5, rect.y + 0.5, rect.width - 1, rect.height - 1);
  Stroke();
  return NS_OK;
}

NS_IMETHODIMP
nsFltkRenderingContext::FillRect(const nsRect& aRect)
{
  NS_ENSURE_STATE(mCairo);
  nsRect rect = DeviceRect(aRect);
  if (rect.IsEmpty())
    return NS_OK;
  BeginPath();
  cairo_rectangle(mCairo, rect.x, rect.y, rect.width, rect.height);
  cairo_fill(mCairo);
  return NS_OK;
}

NS_IMETHODIMP
nsFltkRenderingContext::InvertRect(const nsRect& aRect)
{
  NS_ENSURE_STATE(mCairo);
  nsRect rect = DeviceRect(aRect);
  rect.IntersectRect(rect, SurfaceBounds());
  nsRegion affected(rect);
  affected.And(affected, mState.clip);
  nsRegionRectIterator rects(affected);
  while (const nsRect* part = rects.Next()) {
    void* pixels;
    PRInt32 stride, widthBytes;
    nsresult rv = mSurface->Lock(part->x, part->y, part->width, part->height,
                                 &pixels, &stride, &widthBytes, 0);
    NS_ENSURE_SUCCESS(rv, rv);
    PRBool offscreen;
    mSurface->IsOffscreen(&offscreen);
    unsigned char* line = static_cast<unsigned char*>(pixels);
    for (PRInt32 y = 0; y < part->height; ++y, line += stride) {
      PRUint32* pixel = reinterpret_cast<PRUint32*>(line);
      for (PRInt32 x = 0; x < part->width; ++x) {
        // Preserve premultiplication for translucent offscreen pixels.
        PRUint32 alpha = offscreen ? pixel[x] >> 24 : 255;
        PRUint32 rgb = alpha * 0x00010101 - (pixel[x] & 0x00ffffff);
        pixel[x] = (pixel[x] & 0xff000000) | rgb;
      }
    }
    mSurface->Unlock();
  }
  return NS_OK;
}

NS_IMETHODIMP
nsFltkRenderingContext::DrawLine(nscoord aX0, nscoord aY0, nscoord aX1, nscoord aY1)
{
  nsPoint points[] = { nsPoint(aX0, aY0), nsPoint(aX1, aY1) };
  return DrawPath(points, 2, false, false);
}

nsresult
nsFltkRenderingContext::DrawPath(const nsPoint* aPoints, PRInt32 aCount,
                                 bool aClose, bool aFill)
{
  NS_ENSURE_STATE(mCairo);
  if (aCount <= 0)
    return NS_OK;
  BeginPath();
  double offset = aFill ? 0 : 0.5;
  for (PRInt32 i = 0; i < aCount; ++i) {
    nsPoint point(aPoints[i]);
    mTranMatrix->TransformCoord(&point.x, &point.y);
    if (i == 0)
      cairo_move_to(mCairo, point.x + offset, point.y + offset);
    else
      cairo_line_to(mCairo, point.x + offset, point.y + offset);
  }
  if (aClose)
    cairo_close_path(mCairo);
  if (aFill)
    cairo_fill(mCairo);
  else
    Stroke();
  return NS_OK;
}

nsresult
nsFltkRenderingContext::Arc(const nsRect& aRect, float aStart, float aEnd, bool aFill)
{
  NS_ENSURE_STATE(mCairo);
  nsRect rect = DeviceRect(aRect);
  if (rect.IsEmpty())
    return NS_OK;
  BeginPath();
  cairo_save(mCairo);
  cairo_translate(mCairo, rect.x + rect.width / 2.0, rect.y + rect.height / 2.0);
  cairo_scale(mCairo, rect.width / 2.0, rect.height / 2.0);
  if (aFill && fabs(aEnd - aStart) < 360)
    cairo_move_to(mCairo, 0, 0);
  cairo_arc_negative(mCairo, 0, 0, 1, -aStart * kRadians, -aEnd * kRadians);
  cairo_restore(mCairo);
  if (aFill)
    cairo_fill(mCairo);
  else
    Stroke();
  return NS_OK;
}

static void
WidenText(const char* aText, PRUint32 aLength, nsString& aWide)
{
  for (PRUint32 i = 0; i < aLength; ++i)
    aWide.Append(static_cast<unsigned char>(aText[i]));
}

nsresult
nsFltkRenderingContext::BeginText()
{
  NS_ENSURE_STATE(mCairo && mState.font);
  nsFontHandle face;
  nsresult rv = mState.font->GetFontHandle(face);
  NS_ENSURE_SUCCESS(rv, rv);
  NS_ENSURE_TRUE(face, NS_ERROR_NOT_AVAILABLE);

  cairo_save(mCairo);
  float xx = 1, yx = 0, xy = 0, yy = 1, x, y;
  mTranMatrix->TransformNoXLate(&xx, &yx);
  mTranMatrix->TransformNoXLate(&xy, &yy);
  mTranMatrix->GetTranslation(&x, &y);
  cairo_matrix_t matrix;
  cairo_matrix_init(&matrix, xx, yx, xy, yy, x, y);
  cairo_set_matrix(mCairo, &matrix);
  cairo_set_font_face(mCairo, static_cast<cairo_font_face_t*>(face));
  nscoord size = mState.font->Font().size;
  cairo_set_font_size(mCairo, size > 0 ? size : 1);
  return NS_OK;
}

nsresult
nsFltkRenderingContext::MeasureText(const PRUnichar* aText, PRUint32 aLength,
                                    cairo_text_extents_t& aExtents)
{
  nsresult rv = BeginText();
  NS_ENSURE_SUCCESS(rv, rv);
  cairo_text_extents(mCairo, NS_ConvertUTF16toUTF8(aText, aLength).get(), &aExtents);
  cairo_restore(mCairo);
  return cairo_status(mCairo) == CAIRO_STATUS_SUCCESS ? NS_OK : NS_ERROR_FAILURE;
}

NS_IMETHODIMP
nsFltkRenderingContext::GetWidthInternal(const char* aText, PRUint32 aLength,
                                         nscoord& aWidth)
{
  nsAutoString wide;
  WidenText(aText, aLength, wide);
  return GetWidthInternal(wide.get(), wide.Length(), aWidth, nsnull);
}

NS_IMETHODIMP
nsFltkRenderingContext::GetWidthInternal(const PRUnichar* aText, PRUint32 aLength,
                                         nscoord& aWidth, PRInt32* aFontID)
{
  cairo_text_extents_t extents;
  nsresult rv = MeasureText(aText, aLength, extents);
  NS_ENSURE_SUCCESS(rv, rv);
  aWidth = NSToCoordRound(extents.x_advance);
  if (aFontID)
    *aFontID = 0;
  return NS_OK;
}

NS_IMETHODIMP
nsFltkRenderingContext::GetTextDimensionsInternal(const char* aText, PRUint32 aLength,
                                                  nsTextDimensions& aDimensions)
{
  nsAutoString wide;
  WidenText(aText, aLength, wide);
  return GetTextDimensionsInternal(wide.get(), wide.Length(), aDimensions, nsnull);
}

NS_IMETHODIMP
nsFltkRenderingContext::GetTextDimensionsInternal(const PRUnichar* aText, PRUint32 aLength,
                                                  nsTextDimensions& aDimensions, PRInt32* aFontID)
{
  nsresult rv = GetWidthInternal(aText, aLength, aDimensions.width, aFontID);
  NS_ENSURE_SUCCESS(rv, rv);
  mState.font->GetMaxAscent(aDimensions.ascent);
  return mState.font->GetMaxDescent(aDimensions.descent);
}

NS_IMETHODIMP
nsFltkRenderingContext::DrawStringInternal(const char* aText, PRUint32 aLength,
                                            nscoord aX, nscoord aY, const nscoord* aSpacing)
{
  nsAutoString wide;
  WidenText(aText, aLength, wide);
  return DrawStringInternal(wide.get(), wide.Length(), aX, aY, 0, aSpacing);
}

NS_IMETHODIMP
nsFltkRenderingContext::DrawStringInternal(const PRUnichar* aText, PRUint32 aLength,
                                            nscoord aX, nscoord aY, PRInt32,
                                            const nscoord* aSpacing)
{
  nsresult rv = BeginText();
  NS_ENSURE_SUCCESS(rv, rv);
  BeginPath();
  if (!aSpacing) {
    cairo_move_to(mCairo, aX, aY);
    cairo_show_text(mCairo, NS_ConvertUTF16toUTF8(aText, aLength).get());
  } else {
    for (PRUint32 i = 0; i < aLength;) {
      PRUint32 units = 1;
      if (aText[i] >= 0xd800 && aText[i] <= 0xdbff && i + 1 < aLength &&
          aText[i + 1] >= 0xdc00 && aText[i + 1] <= 0xdfff)
        units = 2;
      cairo_move_to(mCairo, aX, aY);
      cairo_show_text(mCairo, NS_ConvertUTF16toUTF8(aText + i, units).get());
      while (units--)
        aX += aSpacing[i++];
    }
  }
  cairo_new_path(mCairo);
  cairo_restore(mCairo);
  return cairo_status(mCairo) == CAIRO_STATUS_SUCCESS ? NS_OK : NS_ERROR_FAILURE;
}

NS_IMETHODIMP
nsFltkRenderingContext::CopyOffScreenBits(nsIDrawingSurface* aSource, PRInt32 aX,
                                          PRInt32 aY, const nsRect& aDest,
                                          PRUint32 aFlags)
{
  NS_ENSURE_STATE(mCairo && mPrimarySurface);
  nsCOMPtr<nsIFltkDrawingSurface> source = do_QueryInterface(aSource);
  NS_ENSURE_TRUE(source && source->CairoSurface(), NS_ERROR_INVALID_ARG);
  nsIFltkDrawingSurface* dest = (aFlags & NS_COPYBITS_TO_BACK_BUFFER) ?
                                mSurface.get() : mPrimarySurface.get();
  if (aFlags & NS_COPYBITS_XFORM_SOURCE_VALUES)
    mTranMatrix->TransformCoord(&aX, &aY);
  nsRect bounds = (aFlags & NS_COPYBITS_XFORM_DEST_VALUES) ? DeviceRect(aDest) : aDest;
  if (bounds.IsEmpty())
    return NS_OK;

  cairo_t* cairo = cairo_create(dest->CairoSurface());
  ApplyClip(cairo);
  cairo_rectangle(cairo, bounds.x, bounds.y, bounds.width, bounds.height);
  cairo_clip(cairo);
  cairo_set_operator(cairo, CAIRO_OPERATOR_SOURCE);
  cairo_set_source_surface(cairo, source->CairoSurface(),
                           static_cast<double>(bounds.x) - aX,
                           static_cast<double>(bounds.y) - aY);
  cairo_paint(cairo);
  bool ok = cairo_status(cairo) == CAIRO_STATUS_SUCCESS;
  cairo_destroy(cairo);
  return ok ? NS_OK : NS_ERROR_FAILURE;
}

} // namespace

NS_IMETHODIMP
CreateFltkRenderingContext(nsISupports* aOuter, REFNSIID aIID, void** aResult)
{
  return nsFltkRenderingContextConstructor(aOuter, aIID, aResult);
}

NS_IMETHODIMP
CreateFltkRegion(nsISupports* aOuter, REFNSIID aIID, void** aResult)
{
  return nsFltkRegionConstructor(aOuter, aIID, aResult);
}
