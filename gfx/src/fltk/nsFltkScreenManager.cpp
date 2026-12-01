/* SPDX-License-Identifier: MPL-1.1 */

#include "nsGfxCIID.h"
#include "nsIGenericFactory.h"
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

static const nsModuleComponentInfo kComponents[] = {
  { "FLTK Screen Manager", NS_SCREENMANAGER_CID,
    "@mozilla.org/gfx/screenmanager;1", nsFltkScreenManagerConstructor }
};

NS_IMPL_NSGETMODULE(nsGfxFltkModule, kComponents)
