/* SPDX-License-Identifier: MPL-1.1 */

#include "nsIImage.h"
#include "nsIGenericFactory.h"
#include "nsIRenderingContext.h"
#include "nsRegion.h"

#include <cairo.h>
#include <limits.h>
#include <stdlib.h>

namespace {

class nsFltkImage : public nsIImage
{
public:
  nsFltkImage()
    : mWidth(0), mHeight(0), mStride(0), mAlphaStride(0), mAlphaDepth(0),
      mBits(nsnull), mAlpha(nsnull), mPixels(nsnull), mSurface(nsnull) {}
  virtual ~nsFltkImage()
  {
    if (mSurface)
      cairo_surface_destroy(mSurface);
    free(mPixels);
    free(mAlpha);
    free(mBits);
  }

  NS_DECL_ISUPPORTS
  virtual nsresult Init(PRInt32 aWidth, PRInt32 aHeight, PRInt32 aDepth,
                        nsMaskRequirements aMask);
  virtual PRInt32 GetBytesPix() { return 3; }
  virtual PRBool GetIsRowOrderTopToBottom() { return PR_TRUE; }
  virtual PRInt32 GetWidth() { return mWidth; }
  virtual PRInt32 GetHeight() { return mHeight; }
  virtual PRUint8* GetBits() { return mBits; }
  virtual PRInt32 GetLineStride() { return mStride; }
  virtual PRBool GetHasAlphaMask() { return mAlphaDepth != 0; }
  virtual PRUint8* GetAlphaBits() { return mAlpha; }
  virtual PRInt32 GetAlphaLineStride() { return mAlphaStride; }
  virtual void ImageUpdated(nsIDeviceContext*, PRUint8, nsIntRect* aRect);
  virtual PRBool GetIsImageComplete() { return mDecoded.IsEqual(nsRegion(Bounds())); }
  virtual nsresult Optimize(nsIDeviceContext*) { return NS_OK; }
  virtual nsColorMap* GetColorMap() { return nsnull; }
  virtual PRInt8 GetAlphaDepth() { return mAlphaDepth; }
  virtual void* GetBitInfo() { return nsnull; }
  NS_IMETHOD LockImagePixels(PRBool) { return NS_OK; }
  NS_IMETHOD UnlockImagePixels(PRBool) { return NS_OK; }

  NS_IMETHOD Draw(nsIRenderingContext& aContext, nsIDrawingSurface* aSurface,
                  PRInt32 aX, PRInt32 aY, PRInt32 aWidth, PRInt32 aHeight)
  {
    return Draw(aContext, aSurface, 0, 0, mWidth, mHeight,
                aX, aY, aWidth, aHeight);
  }
  NS_IMETHOD Draw(nsIRenderingContext& aContext, nsIDrawingSurface* aSurface,
                  PRInt32 aSX, PRInt32 aSY, PRInt32 aSWidth, PRInt32 aSHeight,
                  PRInt32 aDX, PRInt32 aDY, PRInt32 aDWidth, PRInt32 aDHeight);
  NS_IMETHOD DrawTile(nsIRenderingContext& aContext, nsIDrawingSurface* aSurface,
                      PRInt32 aOffsetX, PRInt32 aOffsetY, PRInt32 aPadX,
                      PRInt32 aPadY, const nsRect& aTile);
  NS_IMETHOD DrawToImage(nsIImage* aImage, PRInt32 aX, PRInt32 aY,
                         PRInt32 aWidth, PRInt32 aHeight);

private:
  nsRect Bounds() const { return nsRect(0, 0, mWidth, mHeight); }
  static nsresult Paint(cairo_t* aContext, cairo_surface_t* aSurface,
                        const nsRect& aSource, const nsRect& aDest);
  static unsigned ReadAlpha(const PRUint8* aRow, PRInt8 aDepth, PRInt32 aX)
  {
    if (aDepth == 8)
      return aRow[aX];
    if (aDepth == 1 && !(aRow[aX / 8] & (0x80 >> (aX % 8))))
      return 0;
    return 255;
  }
  static unsigned Premultiply(unsigned aComponent, unsigned aAlpha)
  {
    return (aComponent * aAlpha + 127) / 255;
  }

  PRInt32 mWidth, mHeight, mStride, mAlphaStride;
  PRInt8 mAlphaDepth;
  PRUint8* mBits;
  PRUint8* mAlpha;
  PRUint32* mPixels;
  cairo_surface_t* mSurface;
  nsRegion mDecoded;
};

NS_IMPL_ISUPPORTS1(nsFltkImage, nsIImage)
NS_GENERIC_FACTORY_CONSTRUCTOR(nsFltkImage)

nsresult
nsFltkImage::Init(PRInt32 aWidth, PRInt32 aHeight, PRInt32 aDepth, nsMaskRequirements aMask)
{
  NS_ENSURE_STATE(!mBits && !mSurface);
  if (aWidth <= 0 || aHeight <= 0 || aDepth != 24 || aWidth > (INT_MAX - 3) / 4 ||
      static_cast<size_t>(aHeight) > static_cast<size_t>(-1) / (aWidth * 4))
    return NS_ERROR_INVALID_ARG;

  int stride = (aWidth * 3 + 3) & ~3;
  PRInt8 alphaDepth = aMask == nsMaskRequirements_kNeeds8Bit ? 8 :
                      aMask == nsMaskRequirements_kNeeds1Bit ? 1 : 0;
  int alphaStride = alphaDepth == 8 ? (aWidth + 3) & ~3 :
                    alphaDepth == 1 ? ((aWidth + 7) / 8 + 3) & ~3 : 0;
  PRUint8* bits = static_cast<PRUint8*>(calloc(aHeight, stride));
  PRUint8* alpha = alphaStride ? static_cast<PRUint8*>(calloc(aHeight, alphaStride)) : nsnull;
  PRUint32* pixels = static_cast<PRUint32*>(calloc(aHeight, aWidth * 4));
  if (!bits || (alphaStride && !alpha) || !pixels) {
    free(bits);
    free(alpha);
    free(pixels);
    return NS_ERROR_OUT_OF_MEMORY;
  }

  cairo_surface_t* surface = cairo_image_surface_create_for_data(
      reinterpret_cast<unsigned char*>(pixels), CAIRO_FORMAT_ARGB32,
      aWidth, aHeight, aWidth * 4);
  if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
    cairo_surface_destroy(surface);
    free(bits);
    free(alpha);
    free(pixels);
    return NS_ERROR_FAILURE;
  }

  mWidth = aWidth;
  mHeight = aHeight;
  mStride = stride;
  mAlphaStride = alphaStride;
  mAlphaDepth = alphaDepth;
  mBits = bits;
  mAlpha = alpha;
  mPixels = pixels;
  mSurface = surface;
  return NS_OK;
}

void
nsFltkImage::ImageUpdated(nsIDeviceContext*, PRUint8, nsIntRect* aUpdate)
{
  if (!mSurface)
    return;
  nsRect update;
  const nsRect requested = aUpdate ? nsRect(aUpdate->x, aUpdate->y, aUpdate->width, aUpdate->height)
                                   : Bounds();
  update.IntersectRect(requested, Bounds());
  if (update.IsEmpty())
    return;
  cairo_surface_flush(mSurface);
  for (PRInt32 y = update.y; y < update.YMost(); ++y) {
    const PRUint8* rgb = mBits + static_cast<size_t>(y) * mStride + update.x * 3;
    const PRUint8* mask = mAlpha ? mAlpha + static_cast<size_t>(y) * mAlphaStride : nsnull;
    PRUint32* dest = mPixels + static_cast<size_t>(y) * mWidth + update.x;
    for (PRInt32 x = update.x; x < update.XMost(); ++x, rgb += 3) {
      unsigned alpha = ReadAlpha(mask, mAlphaDepth, x);
      *dest++ = (alpha << 24) | (Premultiply(rgb[0], alpha) << 16) |
                (Premultiply(rgb[1], alpha) << 8) | Premultiply(rgb[2], alpha);
    }
  }
  cairo_surface_mark_dirty_rectangle(mSurface, update.x, update.y, update.width, update.height);
  mDecoded.Or(mDecoded, update);
}

nsresult
nsFltkImage::Paint(cairo_t* aContext, cairo_surface_t* aSurface,
                   const nsRect& aSource, const nsRect& aDest)
{
  if (aSource.IsEmpty() || aDest.IsEmpty())
    return NS_OK;
  cairo_save(aContext);
  cairo_new_path(aContext);
  cairo_rectangle(aContext, aDest.x, aDest.y, aDest.width, aDest.height);
  cairo_clip(aContext);
  cairo_translate(aContext, aDest.x, aDest.y);
  cairo_scale(aContext, static_cast<double>(aDest.width) / aSource.width,
              static_cast<double>(aDest.height) / aSource.height);
  cairo_set_source_surface(aContext, aSurface, -static_cast<double>(aSource.x),
                           -static_cast<double>(aSource.y));
  cairo_paint(aContext);
  cairo_restore(aContext);
  return cairo_status(aContext) == CAIRO_STATUS_SUCCESS ? NS_OK : NS_ERROR_FAILURE;
}

NS_IMETHODIMP
nsFltkImage::Draw(nsIRenderingContext& aContext, nsIDrawingSurface*,
                   PRInt32 aSX, PRInt32 aSY, PRInt32 aSWidth, PRInt32 aSHeight,
                   PRInt32 aDX, PRInt32 aDY, PRInt32 aDWidth, PRInt32 aDHeight)
{
  NS_ENSURE_STATE(mSurface);
  void* native;
  nsresult rv = aContext.RetrieveCurrentNativeGraphicData(&native);
  NS_ENSURE_SUCCESS(rv, rv);
  NS_ENSURE_TRUE(native, NS_ERROR_NOT_INITIALIZED);
  return Paint(static_cast<cairo_t*>(native), mSurface,
               nsRect(aSX, aSY, aSWidth, aSHeight), nsRect(aDX, aDY, aDWidth, aDHeight));
}

NS_IMETHODIMP
nsFltkImage::DrawTile(nsIRenderingContext& aContext, nsIDrawingSurface*,
                       PRInt32 aOffsetX, PRInt32 aOffsetY, PRInt32 aPadX,
                       PRInt32 aPadY, const nsRect& aTile)
{
  NS_ENSURE_STATE(mSurface);
  if (aTile.IsEmpty())
    return NS_OK;
  void* native;
  nsresult rv = aContext.RetrieveCurrentNativeGraphicData(&native);
  NS_ENSURE_SUCCESS(rv, rv);
  NS_ENSURE_TRUE(native, NS_ERROR_NOT_INITIALIZED);
  if (aPadX < 0 || aPadY < 0 || aPadX > INT_MAX - mWidth || aPadY > INT_MAX - mHeight)
    return NS_ERROR_INVALID_ARG;

  cairo_surface_t* tile = mSurface;
  if (aPadX || aPadY) {
    tile = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, mWidth + aPadX, mHeight + aPadY);
    cairo_t* context = cairo_create(tile);
    rv = Paint(context, mSurface, Bounds(), Bounds());
    cairo_destroy(context);
    if (NS_FAILED(rv)) {
      cairo_surface_destroy(tile);
      return rv;
    }
  }

  cairo_t* cairo = static_cast<cairo_t*>(native);
  cairo_save(cairo);
  cairo_new_path(cairo);
  cairo_rectangle(cairo, aTile.x, aTile.y, aTile.width, aTile.height);
  cairo_clip(cairo);
  cairo_set_source_surface(cairo, tile, static_cast<double>(aTile.x) - aOffsetX,
                           static_cast<double>(aTile.y) - aOffsetY);
  cairo_pattern_set_extend(cairo_get_source(cairo), CAIRO_EXTEND_REPEAT);
  cairo_paint(cairo);
  cairo_restore(cairo);
  if (tile != mSurface)
    cairo_surface_destroy(tile);
  return cairo_status(cairo) == CAIRO_STATUS_SUCCESS ? NS_OK : NS_ERROR_FAILURE;
}

NS_IMETHODIMP
nsFltkImage::DrawToImage(nsIImage* aImage, PRInt32 aX, PRInt32 aY,
                          PRInt32 aWidth, PRInt32 aHeight)
{
  NS_ENSURE_ARG_POINTER(aImage);
  NS_ENSURE_STATE(mSurface);
  // GIF compositing uses the destination's decoder storage rather than
  // drawing into a window. Handle the standard RGB and mask layouts.
  if (aImage->GetBytesPix() != 3 || !aImage->GetIsRowOrderTopToBottom())
    return NS_ERROR_NOT_IMPLEMENTED;
  if (aWidth <= 0 || aHeight <= 0)
    return NS_OK;
  nsRect area;
  area.IntersectRect(nsRect(aX, aY, aWidth, aHeight),
                     nsRect(0, 0, aImage->GetWidth(), aImage->GetHeight()));
  if (area.IsEmpty())
    return NS_OK;
  PRUint8* bits = aImage->GetBits();
  PRUint8* alpha = aImage->GetAlphaBits();
  PRInt8 depth = aImage->GetAlphaDepth();
  NS_ENSURE_TRUE(bits && (!depth || alpha), NS_ERROR_NOT_INITIALIZED);
  cairo_surface_flush(mSurface);
  for (PRInt32 y = area.y; y < area.YMost(); ++y) {
    size_t sourceY = (static_cast<PRInt64>(y) - aY) * mHeight / aHeight;
    PRUint8* rgb = bits + static_cast<size_t>(y) * aImage->GetLineStride() + area.x * 3;
    PRUint8* mask = alpha ? alpha + static_cast<size_t>(y) * aImage->GetAlphaLineStride()
                         : nsnull;
    for (PRInt32 x = area.x; x < area.XMost(); ++x, rgb += 3) {
      size_t sourceX = (static_cast<PRInt64>(x) - aX) * mWidth / aWidth;
      PRUint32 pixel = mPixels[sourceY * mWidth + sourceX];
      unsigned sourceAlpha = pixel >> 24;
      if (!sourceAlpha)
        continue;
      unsigned backgroundAlpha = Premultiply(ReadAlpha(mask, depth, x), 255 - sourceAlpha);
      unsigned outAlpha = sourceAlpha + backgroundAlpha;
      for (int channel = 0; channel < 3; ++channel) {
        unsigned source = (pixel >> (16 - channel * 8)) & 0xff;
        rgb[channel] = static_cast<PRUint8>((source + Premultiply(rgb[channel], backgroundAlpha)) *
                                           255 / outAlpha);
      }
      if (depth == 8)
        mask[x] = static_cast<PRUint8>(outAlpha);
      else if (depth == 1)
        mask[x / 8] |= static_cast<PRUint8>(0x80 >> (x % 8));
    }
  }
  nsIntRect update(area.x, area.y, area.width, area.height);
  aImage->ImageUpdated(nsnull, 0, &update);
  return NS_OK;
}

} // namespace

NS_IMETHODIMP
CreateFltkImage(nsISupports* aOuter, REFNSIID aIID, void** aResult)
{
  return nsFltkImageConstructor(aOuter, aIID, aResult);
}
