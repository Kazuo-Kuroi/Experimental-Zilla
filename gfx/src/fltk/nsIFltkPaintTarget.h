/* SPDX-License-Identifier: MPL-1.1 */
#ifndef nsIFltkPaintTarget_h__
#define nsIFltkPaintTarget_h__

#include "nsIDrawingSurface.h"

class nsRect;
typedef struct _cairo_surface cairo_surface_t;

#define NS_IFLTKDRAWINGSURFACE_IID \
  {0xd544d485, 0xd02b, 0x4910, {0xb2, 0x4d, 0x74, 0x9a, 0x39, 0x1f, 0x9b, 0xa0}}
#define NS_FLTKDRAWINGSURFACE_CID \
  {0xc98610ef, 0x5506, 0x49fe, {0xa9, 0x6d, 0xba, 0x34, 0x7b, 0xcd, 0x41, 0x8b}}
#define NS_IFLTKPAINTTARGET_IID \
  {0x276a757a, 0x4464, 0x48cd, {0xb6, 0xdb, 0xe9, 0x32, 0x35, 0x89, 0x3a, 0x08}}

class nsIFltkDrawingSurface : public nsIDrawingSurface
{
public:
  NS_DEFINE_STATIC_IID_ACCESSOR(NS_IFLTKDRAWINGSURFACE_IID)

  NS_IMETHOD Init(PRInt32 aWidth, PRInt32 aHeight, PRBool aOffscreen) = 0;
  // The Cairo surface is borrowed for the lifetime of this interface.
  virtual cairo_surface_t* CairoSurface() = 0;
  // Present pixels from a window surface during the FLTK draw callback.
  NS_IMETHOD Present(const nsRect& aDamage) = 0;
};

class nsIFltkPaintTarget : public nsISupports
{
public:
  NS_DEFINE_STATIC_IID_ACCESSOR(NS_IFLTKPAINTTARGET_IID)

  // The caller owns a reference. A resize may replace the current surface
  // while a rendering context still holds the old one.
  NS_IMETHOD GetFltkDrawingSurface(nsIFltkDrawingSurface** aSurface) = 0;
};

#endif
