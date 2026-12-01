/* SPDX-License-Identifier: MPL-1.1 */

#include "nsIFltkPaintTarget.h"
#include "nsIGenericFactory.h"
#include "nsRect.h"

#include <FL/fl_draw.H>
#include <cairo.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

namespace {

class nsFltkDrawingSurface : public nsIFltkDrawingSurface
{
public:
  nsFltkDrawingSurface()
    : mPixels(nsnull), mSurface(nsnull), mWidth(0), mHeight(0), mStride(0),
      mOffscreen(PR_FALSE), mLocked(PR_FALSE), mReadOnly(PR_FALSE) {}
  virtual ~nsFltkDrawingSurface()
  {
    if (mSurface)
      cairo_surface_destroy(mSurface);
    free(mPixels);
  }

  NS_DECL_ISUPPORTS
  NS_IMETHOD Init(PRInt32 aWidth, PRInt32 aHeight, PRBool aOffscreen);
  virtual cairo_surface_t* CairoSurface() { return mSurface; }
  NS_IMETHOD Present(const nsRect& aDamage);

  NS_IMETHOD Lock(PRInt32 aX, PRInt32 aY, PRUint32 aWidth, PRUint32 aHeight,
                  void** aBits, PRInt32* aStride, PRInt32* aWidthBytes,
                  PRUint32 aFlags);
  NS_IMETHOD Unlock();
  NS_IMETHOD GetDimensions(PRUint32* aWidth, PRUint32* aHeight)
  {
    *aWidth = mWidth;
    *aHeight = mHeight;
    return NS_OK;
  }
  NS_IMETHOD IsOffscreen(PRBool* aOffscreen)
  {
    *aOffscreen = mOffscreen;
    return NS_OK;
  }
  NS_IMETHOD IsPixelAddressable(PRBool* aAddressable)
  {
    *aAddressable = PR_TRUE;
    return NS_OK;
  }
  NS_IMETHOD GetPixelFormat(nsPixelFormat* aFormat);

private:
  struct Scanlines {
    const PRUint32* pixels;
    int stride;
  };
  static void ReadScanline(void* aData, int aX, int aY, int aWidth,
                           unsigned char* aRGB);

  PRUint32* mPixels;
  cairo_surface_t* mSurface;
  int mWidth, mHeight, mStride;
  PRBool mOffscreen, mLocked, mReadOnly;
  nsRect mLockedRect;
};

NS_IMPL_ISUPPORTS2(nsFltkDrawingSurface, nsIFltkDrawingSurface, nsIDrawingSurface)
NS_GENERIC_FACTORY_CONSTRUCTOR(nsFltkDrawingSurface)

NS_IMETHODIMP
nsFltkDrawingSurface::Init(PRInt32 aWidth, PRInt32 aHeight, PRBool aOffscreen)
{
  NS_ENSURE_STATE(!mSurface);
  if (aWidth <= 0 || aHeight <= 0 || aWidth > INT_MAX / 4 ||
      static_cast<size_t>(aHeight) > static_cast<size_t>(-1) / (aWidth * 4))
    return NS_ERROR_INVALID_ARG;

  int stride = aWidth * 4;
  size_t bytes = static_cast<size_t>(stride) * aHeight;
  PRUint32* pixels = static_cast<PRUint32*>(malloc(bytes));
  NS_ENSURE_TRUE(pixels, NS_ERROR_OUT_OF_MEMORY);
  memset(pixels, aOffscreen ? 0 : 0xff, bytes);
  cairo_surface_t* surface = cairo_image_surface_create_for_data(
      reinterpret_cast<unsigned char*>(pixels),
      aOffscreen ? CAIRO_FORMAT_ARGB32 : CAIRO_FORMAT_RGB24,
      aWidth, aHeight, stride);
  if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
    cairo_surface_destroy(surface);
    free(pixels);
    return NS_ERROR_FAILURE;
  }

  mPixels = pixels;
  mSurface = surface;
  mWidth = aWidth;
  mHeight = aHeight;
  mStride = stride;
  mOffscreen = aOffscreen;
  return NS_OK;
}

NS_IMETHODIMP
nsFltkDrawingSurface::Lock(PRInt32 aX, PRInt32 aY, PRUint32 aWidth,
                           PRUint32 aHeight, void** aBits, PRInt32* aStride,
                           PRInt32* aWidthBytes, PRUint32 aFlags)
{
  NS_ENSURE_STATE(mSurface && !mLocked);
  if (aX < 0 || aY < 0 || aX >= mWidth || aY >= mHeight ||
      !aWidth || !aHeight || aWidth > static_cast<PRUint32>(mWidth - aX) ||
      aHeight > static_cast<PRUint32>(mHeight - aY))
    return NS_ERROR_INVALID_ARG;

  cairo_surface_flush(mSurface);
  *aBits = mPixels + static_cast<size_t>(mWidth) * aY + aX;
  *aStride = mStride;
  *aWidthBytes = aWidth * 4;
  mLockedRect = nsRect(aX, aY, aWidth, aHeight);
  mLocked = PR_TRUE;
  mReadOnly = (aFlags & NS_LOCK_SURFACE_READ_ONLY) != 0;
  return NS_OK;
}

NS_IMETHODIMP
nsFltkDrawingSurface::Unlock()
{
  NS_ENSURE_STATE(mLocked);
  if (!mReadOnly) {
    cairo_surface_mark_dirty_rectangle(mSurface, mLockedRect.x, mLockedRect.y,
                                       mLockedRect.width, mLockedRect.height);
  }
  mLocked = PR_FALSE;
  return NS_OK;
}

NS_IMETHODIMP
nsFltkDrawingSurface::GetPixelFormat(nsPixelFormat* aFormat)
{
  memset(aFormat, 0, sizeof(*aFormat));
  aFormat->mRedZeroMask = aFormat->mGreenZeroMask = aFormat->mBlueZeroMask = 0xff;
  aFormat->mRedMask = 0x00ff0000;
  aFormat->mGreenMask = 0x0000ff00;
  aFormat->mBlueMask = 0x000000ff;
  aFormat->mRedCount = aFormat->mGreenCount = aFormat->mBlueCount = 8;
  aFormat->mRedShift = 16;
  aFormat->mGreenShift = 8;
  if (mOffscreen) {
    aFormat->mAlphaZeroMask = 0xff;
    aFormat->mAlphaMask = 0xff000000;
    aFormat->mAlphaCount = 8;
    aFormat->mAlphaShift = 24;
  }
  return NS_OK;
}

void
nsFltkDrawingSurface::ReadScanline(void* aData, int aX, int aY, int aWidth,
                                  unsigned char* aRGB)
{
  const Scanlines* source = static_cast<const Scanlines*>(aData);
  const PRUint32* pixel = source->pixels + static_cast<size_t>(aY) * source->stride + aX;
  for (int x = 0; x < aWidth; ++x, ++pixel) {
    *aRGB++ = static_cast<unsigned char>(*pixel >> 16);
    *aRGB++ = static_cast<unsigned char>(*pixel >> 8);
    *aRGB++ = static_cast<unsigned char>(*pixel);
  }
}

NS_IMETHODIMP
nsFltkDrawingSurface::Present(const nsRect& aDamage)
{
  NS_ENSURE_STATE(mSurface && !mLocked && !mOffscreen);
  nsRect bounds;
  bounds.IntersectRect(aDamage, nsRect(0, 0, mWidth, mHeight));
  if (bounds.IsEmpty())
    return NS_OK;

  cairo_surface_flush(mSurface);
  Scanlines source = { mPixels + static_cast<size_t>(bounds.y) * mWidth + bounds.x,
                       mWidth };
  fl_draw_image(ReadScanline, &source, bounds.x, bounds.y, bounds.width, bounds.height);
  return NS_OK;
}

} // namespace

NS_IMETHODIMP
CreateFltkDrawingSurface(nsISupports* aOuter, REFNSIID aIID, void** aResult)
{
  return nsFltkDrawingSurfaceConstructor(aOuter, aIID, aResult);
}
