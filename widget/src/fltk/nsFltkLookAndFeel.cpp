/* SPDX-License-Identifier: MPL-1.1 */

#include "nsIGenericFactory.h"
#include "nsXPLookAndFeel.h"

#include <FL/Fl.H>

namespace {

class nsFltkLookAndFeel : public nsXPLookAndFeel
{
protected:
  virtual nsresult NativeGetColor(const nsColorID aID, nscolor& aColor);
};

nsresult
nsFltkLookAndFeel::NativeGetColor(const nsColorID aID, nscolor& aColor)
{
  Fl_Color color;
  switch (aID) {
    case eColor_TextBackground:
    case eColor_window:
    case eColor__moz_field:
      color = FL_BACKGROUND2_COLOR;
      break;
    case eColor_WindowBackground:
    case eColor_WidgetBackground:
    case eColor_activecaption:
    case eColor_appworkspace:
    case eColor_background:
    case eColor_buttonface:
    case eColor_inactiveborder:
    case eColor_menu:
    case eColor_scrollbar:
    case eColor_threedface:
    case eColor__moz_buttonhoverface:
    case eColor__moz_dialog:
    case eColor__moz_cellhighlight:
      color = FL_BACKGROUND_COLOR;
      break;
    case eColor_WidgetSelectBackground:
    case eColor_TextSelectBackground:
    case eColor_highlight:
    case eColor__moz_menuhover:
    case eColor__moz_dragtargetzone:
      color = FL_SELECTION_COLOR;
      break;
    case eColor_WidgetSelectForeground:
    case eColor_TextSelectForeground:
    case eColor_highlighttext:
    case eColor__moz_menuhovertext:
      color = fl_contrast(FL_FOREGROUND_COLOR, FL_SELECTION_COLOR);
      break;
    case eColor_Widget3DHighlight:
    case eColor_buttonhighlight:
    case eColor_threedhighlight:
      color = FL_LIGHT3;
      break;
    case eColor_threedlightshadow:
      color = FL_LIGHT1;
      break;
    case eColor_Widget3DShadow:
    case eColor_buttonshadow:
    case eColor_threedshadow:
    case eColor_inactivecaption:
      color = FL_DARK2;
      break;
    case eColor_threeddarkshadow:
      color = FL_DARK3;
      break;
    case eColor_graytext:
    case eColor_inactivecaptiontext:
      color = FL_INACTIVE_COLOR;
      break;
    case eColor_infobackground:
      color = FL_BACKGROUND2_COLOR;
      break;
    case eColor_WindowForeground:
    case eColor_WidgetForeground:
    case eColor_TextForeground:
    case eColor_activeborder:
    case eColor_buttontext:
    case eColor_captiontext:
    case eColor_infotext:
    case eColor_menutext:
    case eColor_windowframe:
    case eColor_windowtext:
    case eColor__moz_buttondefault:
    case eColor__moz_fieldtext:
    case eColor__moz_dialogtext:
    case eColor__moz_cellhighlighttext:
    case eColor__moz_buttonhovertext:
      color = FL_FOREGROUND_COLOR;
      break;
    default:
      return NS_ERROR_NOT_AVAILABLE;
  }

  uchar red, green, blue;
  Fl::get_color(color, red, green, blue);
  aColor = NS_RGB(red, green, blue);
  return NS_OK;
}

NS_GENERIC_FACTORY_CONSTRUCTOR(nsFltkLookAndFeel)

} // namespace

NS_IMETHODIMP
CreateFltkLookAndFeel(nsISupports* aOuter, REFNSIID aIID, void** aResult)
{
  return nsFltkLookAndFeelConstructor(aOuter, aIID, aResult);
}
