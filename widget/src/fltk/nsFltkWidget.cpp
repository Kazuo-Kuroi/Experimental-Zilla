/* SPDX-License-Identifier: MPL-1.1 */

#include "nsWeakReference.h"
#include "nsBaseWidget.h"
#include "nsClipboardHelper.h"
#include "nsHTMLFormatConverter.h"
#include "nsTransferable.h"
#include "nsComponentManagerUtils.h"
#include "nsGfxCIID.h"
#include "nsIDOMKeyEvent.h"
#include "nsIFltkPaintTarget.h"
#include "nsIKBStateControl.h"
#include "nsIGenericFactory.h"
#include "nsIRegion.h"
#include "nsIRenderingContext.h"
#include "nsWidgetsCID.h"
#include "prinrval.h"

#include <FL/Fl.H>
#include <FL/Fl_Window.H>
#include <FL/fl_utf8.h>
#include <FL/fl_draw.H>
#include <FL/x.H>
#include <list>

nsresult EnsureFltkUIThread();
NS_IMETHODIMP CreateFltkAppShell(nsISupports*, REFNSIID, void**);
NS_IMETHODIMP CreateFltkClipboard(nsISupports*, REFNSIID, void**);
NS_IMETHODIMP CreateFltkDragService(nsISupports*, REFNSIID, void**);
int HandleFltkDropEvent(nsIWidget*, Fl_Window*, int);
NS_IMETHODIMP CreateFltkLookAndFeel(nsISupports*, REFNSIID, void**);

namespace {

class nsFltkWidget;

class NativeWindow : public Fl_Window
{
public:
  NativeWindow(nsFltkWidget* aOwner, const nsRect& aRect);
  virtual ~NativeWindow();
  virtual int handle(int aEvent);
  virtual void resize(int aX, int aY, int aWidth, int aHeight);
  virtual void draw();
  virtual void hide();
  nsresult CaptureMouse(PRBool aCapture);
  void Retire();
  static nsFltkWidget* OwnerFor(void* aHandle);

private:
  friend class nsFltkWidget;

  class CallbackScope {
  public:
    explicit CallbackScope(NativeWindow* aWindow) : mWindow(aWindow)
    {
      if (mWindow)
        ++mWindow->mCallbackDepth;
    }
    ~CallbackScope()
    {
      if (mWindow && --mWindow->mCallbackDepth == 0 && !mWindow->mOwner &&
          !mWindow->mDeleteQueued) {
        mWindow->mDeleteQueued = true;
        Fl::delete_widget(mWindow);
      }
    }
  private:
    NativeWindow* mWindow;
  };

  static void Close(Fl_Widget*, void* aData);
  static int DispatchCapturedInput(int aEvent, Fl_Window* aWindow);
  static std::list<NativeWindow*> sWindows;
  static NativeWindow* sMouseCapture;
  static Fl_Event_Dispatch sPreviousDispatch;
  nsFltkWidget* mOwner;
  unsigned int mCallbackDepth;
  bool mDeleteQueued;
};

Fl_Cursor
FltkCursor(nsCursor aCursor)
{
  switch (aCursor) {
    case eCursor_wait:
    case eCursor_spinning:
      return FL_CURSOR_WAIT;
    case eCursor_select:
    case eCursor_vertical_text:
      return FL_CURSOR_INSERT;
    case eCursor_hyperlink:
    case eCursor_grab:
      return FL_CURSOR_HAND;
    case eCursor_n_resize: return FL_CURSOR_N;
    case eCursor_s_resize: return FL_CURSOR_S;
    case eCursor_w_resize: return FL_CURSOR_W;
    case eCursor_e_resize: return FL_CURSOR_E;
    case eCursor_nw_resize: return FL_CURSOR_NW;
    case eCursor_se_resize: return FL_CURSOR_SE;
    case eCursor_ne_resize: return FL_CURSOR_NE;
    case eCursor_sw_resize: return FL_CURSOR_SW;
    case eCursor_nwse_resize: return FL_CURSOR_NWSE;
    case eCursor_nesw_resize: return FL_CURSOR_NESW;
    case eCursor_row_resize:
    case eCursor_ns_resize:
      return FL_CURSOR_NS;
    case eCursor_col_resize:
    case eCursor_ew_resize:
      return FL_CURSOR_WE;
    case eCursor_crosshair:
    case eCursor_cell:
      return FL_CURSOR_CROSS;
    case eCursor_move:
    case eCursor_grabbing:
    case eCursor_all_scroll:
      return FL_CURSOR_MOVE;
    case eCursor_help: return FL_CURSOR_HELP;
    case eCursor_none: return FL_CURSOR_NONE;
    default: return FL_CURSOR_ARROW;
  }
}

class nsFltkToolkit : public nsIToolkit
{
public:
  virtual ~nsFltkToolkit() {}
  NS_DECL_ISUPPORTS
  NS_IMETHOD Init(PRThread* aThread)
  {
    return aThread == PR_GetCurrentThread() ?
           EnsureFltkUIThread() : NS_ERROR_NOT_IMPLEMENTED;
  }
};

NS_IMPL_ISUPPORTS1(nsFltkToolkit, nsIToolkit)

class nsFltkWidget : public nsBaseWidget, public nsIFltkPaintTarget,
                     public nsSupportsWeakReference, public nsIKBStateControl
{
public:
  nsFltkWidget()
    : mWindow(nsnull), mParent(nsnull), mPreferredWidth(0), mPreferredHeight(0) {}
  virtual ~nsFltkWidget() { DestroyNative(); }

  NS_DECL_ISUPPORTS_INHERITED
  NS_IMETHOD GetFltkDrawingSurface(nsIFltkDrawingSurface** aSurface);

  NS_IMETHOD Create(nsIWidget* aParent, const nsRect& aRect, EVENT_CALLBACK aCallback,
                    nsIDeviceContext* aContext, nsIAppShell* aShell,
                    nsIToolkit* aToolkit, nsWidgetInitData* aInit);
  NS_IMETHOD Create(nsNativeWidget aParent, const nsRect& aRect, EVENT_CALLBACK aCallback,
                    nsIDeviceContext* aContext, nsIAppShell* aShell,
                    nsIToolkit* aToolkit, nsWidgetInitData* aInit);
  NS_IMETHOD Destroy();
  virtual nsIWidget* GetParent()
  {
    nsIWidget* parent = mParent;
    NS_IF_ADDREF(parent);
    return parent;
  }

  NS_IMETHOD Show(PRBool aShow);
  NS_IMETHOD IsVisible(PRBool& aVisible)
  {
    aVisible = mWindow && mWindow->shown() && mWindow->visible_r();
    return NS_OK;
  }
  NS_IMETHOD ConstrainPosition(PRBool aAllowSlop, PRInt32* aX, PRInt32* aY);
  NS_IMETHOD Move(PRInt32 aX, PRInt32 aY)
  {
    return Resize(aX, aY, mBounds.width, mBounds.height, PR_FALSE);
  }
  NS_IMETHOD Resize(PRInt32 aWidth, PRInt32 aHeight, PRBool aRepaint)
  {
    return Resize(mBounds.x, mBounds.y, aWidth, aHeight, aRepaint);
  }
  NS_IMETHOD Resize(PRInt32 aX, PRInt32 aY, PRInt32 aWidth, PRInt32 aHeight,
                    PRBool aRepaint);
  NS_IMETHOD GetScreenBounds(nsRect& aRect)
  {
    return WidgetToScreen(nsRect(0, 0, mBounds.width, mBounds.height), aRect);
  }
  NS_IMETHOD SetModal(PRBool aModal);
  NS_IMETHOD Enable(PRBool aEnabled);
  NS_IMETHOD IsEnabled(PRBool* aEnabled)
  {
    *aEnabled = mWindow && mWindow->active_r();
    return NS_OK;
  }
  NS_IMETHOD SetFocus(PRBool aRaise);
  NS_IMETHOD CaptureMouse(PRBool aCapture)
  {
    return mWindow ? mWindow->CaptureMouse(aCapture) : NS_ERROR_NOT_INITIALIZED;
  }
  NS_IMETHOD CancelIMEComposition()
  {
    Fl::compose_reset();
    return NS_OK;
  }
  NS_IMETHOD ResetInputState() { return NS_ERROR_NOT_IMPLEMENTED; }
  NS_IMETHOD SetIMEOpenState(PRBool) { return NS_ERROR_NOT_IMPLEMENTED; }
  NS_IMETHOD GetIMEOpenState(PRBool* aOpen)
  {
    NS_ENSURE_ARG_POINTER(aOpen);
    *aOpen = PR_FALSE;
    return NS_ERROR_NOT_IMPLEMENTED;
  }
  NS_IMETHOD SetTitle(const nsAString& aTitle);
  NS_IMETHOD SetCursor(nsCursor aCursor);
  using nsBaseWidget::SetCursor;
  NS_IMETHOD WidgetToScreen(const nsRect& aSource, nsRect& aResult);
  NS_IMETHOD ScreenToWidget(const nsRect& aSource, nsRect& aResult);
  virtual void* GetNativeData(PRUint32 aType);
  virtual nsIFontMetrics* GetFont() { return nsnull; }
  NS_IMETHOD Invalidate(PRBool aSync);
  NS_IMETHOD Invalidate(const nsRect& aRect, PRBool aSync);
  NS_IMETHOD InvalidateRegion(const nsIRegion* aRegion, PRBool aSync);
  NS_IMETHOD Update();
  virtual nsIRenderingContext* GetRenderingContext()
  {
    return mContext ? nsBaseWidget::GetRenderingContext() : nsnull;
  }
  NS_IMETHOD Scroll(PRInt32, PRInt32, nsRect* aClipRect)
  {
    return aClipRect ? Invalidate(*aClipRect, PR_FALSE) : Invalidate(PR_FALSE);
  }
  NS_IMETHOD BeginResizingChildren() { return NS_OK; }
  NS_IMETHOD EndResizingChildren() { return NS_OK; }
  NS_IMETHOD GetPreferredSize(PRInt32& aWidth, PRInt32& aHeight)
  {
    aWidth = mPreferredWidth;
    aHeight = mPreferredHeight;
    return NS_OK;
  }
  NS_IMETHOD SetPreferredSize(PRInt32 aWidth, PRInt32 aHeight)
  {
    mPreferredWidth = aWidth;
    mPreferredHeight = aHeight;
    return NS_OK;
  }

  NS_IMETHOD DispatchEvent(nsGUIEvent* aEvent, nsEventStatus& aStatus);
  NS_IMETHOD SetFont(const nsFont&) { return NS_ERROR_NOT_IMPLEMENTED; }
  NS_IMETHOD SetColorMap(nsColorMap*) { return NS_ERROR_NOT_IMPLEMENTED; }
  NS_IMETHOD SetMenuBar(nsIMenuBar*) { return NS_ERROR_NOT_IMPLEMENTED; }
  NS_IMETHOD ShowMenuBar(PRBool) { return NS_ERROR_NOT_IMPLEMENTED; }
  NS_IMETHOD CaptureRollupEvents(nsIRollupListener*, PRBool, PRBool)
  {
    return NS_ERROR_NOT_IMPLEMENTED;
  }

  int HandleInput(int aEvent);
  void NativeResized(const nsRect& aRect);
  void NativePaint(const nsRect& aRect);
  void DispatchSimpleEvent(PRUint32 aMessage);

private:
  void DestroyNative();
  int HandleKey(int aEvent);
  void DispatchCommittedText(const nsACString& aText);
  nsCOMPtr<nsIFltkDrawingSurface> mSurface;
  NativeWindow* mWindow;
  nsIWidget* mParent; // The parent's child list owns a reference to this widget.
  PRInt32 mPreferredWidth;
  PRInt32 mPreferredHeight;
};

NS_IMPL_ISUPPORTS_INHERITED3(nsFltkWidget, nsBaseWidget, nsIFltkPaintTarget,
                             nsISupportsWeakReference, nsIKBStateControl)

std::list<NativeWindow*> NativeWindow::sWindows;
NativeWindow* NativeWindow::sMouseCapture = nsnull;
Fl_Event_Dispatch NativeWindow::sPreviousDispatch = nsnull;

NativeWindow::NativeWindow(nsFltkWidget* aOwner, const nsRect& aRect)
  : Fl_Window(aRect.x, aRect.y, aRect.width, aRect.height),
    mOwner(aOwner), mCallbackDepth(0), mDeleteQueued(false)
{
  end();
  callback(Close, this);
  sWindows.push_back(this);
}

NativeWindow::~NativeWindow()
{
  sWindows.remove(this);
}

nsFltkWidget*
NativeWindow::OwnerFor(void* aHandle)
{
  for (std::list<NativeWindow*>::const_iterator i = sWindows.begin();
       i != sWindows.end(); ++i) {
    if (static_cast<Fl_Window*>(*i) == aHandle)
      return (*i)->mOwner;
  }
  return nsnull;
}

void
NativeWindow::Close(Fl_Widget*, void* aData)
{
  NativeWindow* window = static_cast<NativeWindow*>(aData);
  CallbackScope scope(window);
  if (window->mOwner)
    window->mOwner->DispatchSimpleEvent(NS_XUL_CLOSE);
}

int
NativeWindow::handle(int aEvent)
{
  CallbackScope scope(this);
  // Let FLTK route events to native child windows first.
  int handled = Fl_Window::handle(aEvent);
  // FLTK considers hover events handled even when its group has no child
  // recipient. Deliver them to Gecko at the window that owns the hover.
  const bool hover = (aEvent == FL_ENTER || aEvent == FL_LEAVE || aEvent == FL_MOVE) &&
                     (children() == 0 || Fl::belowmouse() == this);
  if (mOwner && (hover || aEvent == FL_FOCUS || aEvent == FL_UNFOCUS || !handled))
    return mOwner->HandleInput(aEvent) || handled;
  return handled;
}

void
NativeWindow::resize(int aX, int aY, int aWidth, int aHeight)
{
  CallbackScope scope(this);
  Fl_Window::resize(aX, aY, aWidth, aHeight);
  if (mOwner)
    mOwner->NativeResized(nsRect(x(), y(), w(), h()));
}

void
NativeWindow::draw()
{
  CallbackScope scope(this);
  Fl_Window::draw();
  if (mOwner) {
    int x, y, width, height;
    fl_clip_box(0, 0, w(), h(), x, y, width, height);
    if (width > 0 && height > 0)
      mOwner->NativePaint(nsRect(x, y, width, height));
  }
}

int
NativeWindow::DispatchCapturedInput(int aEvent, Fl_Window* aWindow)
{
  NativeWindow* capture = sMouseCapture;
  if (capture && capture->mOwner && aWindow == capture &&
      (aEvent == FL_MOVE || aEvent == FL_DRAG ||
       aEvent == FL_PUSH || aEvent == FL_RELEASE)) {
    const int x = Fl::event_x_root() - capture->x_root();
    const int y = Fl::event_y_root() - capture->y_root();
    if (x < 0 || y < 0 || x >= capture->w() || y >= capture->h()) {
      // FLTK's usual hit testing drops events that fall outside the window.
      CallbackScope scope(capture);
      if (aEvent == FL_PUSH)
        Fl::pushed(capture);
      else if (aEvent == FL_RELEASE)
        Fl::pushed(0);
      return capture->mOwner->HandleInput(aEvent);
    }
  }
  return sPreviousDispatch ? sPreviousDispatch(aEvent, aWindow) :
                             Fl::handle_(aEvent, aWindow);
}

nsresult
NativeWindow::CaptureMouse(PRBool aCapture)
{
  if (!aCapture) {
    if (sMouseCapture == this) {
      sMouseCapture = nsnull;
      if (Fl::event_dispatch() == DispatchCapturedInput)
        Fl::event_dispatch(sPreviousDispatch);
      sPreviousDispatch = nsnull;
      XUngrabPointer(fl_display, CurrentTime);
      XFlush(fl_display);
    }
    return NS_OK;
  }

  NS_ENSURE_STATE(shown() && visible_r());
  int result = XGrabPointer(fl_display, fl_xid(this), False,
                            ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                            GrabModeAsync, GrabModeAsync, None, None, CurrentTime);
  NS_ENSURE_TRUE(result == GrabSuccess, NS_ERROR_FAILURE);
  if (!sMouseCapture) {
    sPreviousDispatch = Fl::event_dispatch();
    Fl::event_dispatch(DispatchCapturedInput);
  }
  sMouseCapture = this;
  return NS_OK;
}

void
NativeWindow::hide()
{
  CallbackScope scope(this);
  CaptureMouse(PR_FALSE);
  Fl_Window::hide();
}

void
NativeWindow::Retire()
{
  CallbackScope scope(this);
  mOwner = nsnull;
  hide();
  if (parent())
    parent()->remove(*this);
  // CallbackScope delays deletion until nested FLTK dispatch has unwound.
}

NS_IMETHODIMP
nsFltkWidget::Create(nsNativeWidget aParent, const nsRect& aRect, EVENT_CALLBACK aCallback,
                     nsIDeviceContext* aContext, nsIAppShell* aShell,
                     nsIToolkit* aToolkit, nsWidgetInitData* aInit)
{
  nsFltkWidget* parent = NativeWindow::OwnerFor(aParent);
  NS_ENSURE_TRUE(!aParent || parent, NS_ERROR_INVALID_ARG);
  return Create(parent, aRect, aCallback, aContext, aShell, aToolkit, aInit);
}

NS_IMETHODIMP
nsFltkWidget::Create(nsIWidget* aParent, const nsRect& aRect, EVENT_CALLBACK aCallback,
                     nsIDeviceContext* aContext, nsIAppShell* aShell,
                     nsIToolkit* aToolkit, nsWidgetInitData* aInit)
{
  NS_ENSURE_STATE(!mWindow && !mIsDestroying);
  nsresult rv = EnsureFltkUIThread();
  NS_ENSURE_SUCCESS(rv, rv);
  nsCOMPtr<nsIWidget> self(this);
  mWindowType = aInit ? aInit->mWindowType :
                (aParent ? eWindowType_child : eWindowType_toplevel);
  if (mWindowType != eWindowType_child && mWindowType != eWindowType_toplevel &&
      mWindowType != eWindowType_dialog && mWindowType != eWindowType_popup &&
      mWindowType != eWindowType_invisible)
    return NS_ERROR_NOT_IMPLEMENTED;

  Fl_Window* parentWindow = nsnull;
  if (aParent) {
    void* handle = aParent->GetNativeData(NS_NATIVE_WIDGET);
    NS_ENSURE_TRUE(NativeWindow::OwnerFor(handle), NS_ERROR_INVALID_ARG);
    if (mWindowType == eWindowType_child)
      parentWindow = static_cast<Fl_Window*>(handle);
  }

  mBounds = aRect;
  mBounds.width = PR_MAX(1, aRect.width);
  mBounds.height = PR_MAX(1, aRect.height);
  Fl_Group* previousGroup = Fl_Group::current();
  Fl_Group::current(0);
  mWindow = new NativeWindow(this, mBounds);
  Fl_Group::current(previousGroup);
  NS_ENSURE_TRUE(mWindow, NS_ERROR_OUT_OF_MEMORY);
  mWindow->default_cursor(FltkCursor(mCursor));
  if (parentWindow)
    parentWindow->add(*mWindow);
  if (mWindowType == eWindowType_popup)
    mWindow->set_override();
  if (aInit && aInit->mBorderStyle == eBorderStyle_none)
    mWindow->border(0);

  mParent = aParent;
  BaseCreate(aParent, aRect, aCallback, aContext, aShell, aToolkit, aInit);
  DispatchSimpleEvent(NS_CREATE);
  return NS_OK;
}

void
nsFltkWidget::DestroyNative()
{
  NativeWindow* window = mWindow;
  mWindow = nsnull;
  mSurface = nsnull;
  // Hold both native windows while FLTK detaches the child. A focus
  // callback can enter a nested loop and destroy its parent.
  NativeWindow::CallbackScope windowScope(window);
  NativeWindow::CallbackScope parentScope(
      window ? static_cast<NativeWindow*>(window->parent()) : nsnull);
  if (window)
    window->Retire();

  while (mFirstChild) {
    nsCOMPtr<nsIWidget> child = mFirstChild;
    child->Destroy();
  }
}

NS_IMETHODIMP
nsFltkWidget::Destroy()
{
  if (mIsDestroying)
    return NS_OK;

  nsCOMPtr<nsIWidget> self(this);
  mIsDestroying = PR_TRUE;
  // Unlink before callbacks can reenter the parent's destruction.
  nsBaseWidget::Destroy();
  mParent = nsnull;
  DestroyNative();
  DispatchSimpleEvent(NS_DESTROY);
  mEventCallback = nsnull;
  mOnDestroyCalled = PR_TRUE;
  OnDestroy();
  return NS_OK;
}

NS_IMETHODIMP
nsFltkWidget::Show(PRBool aShow)
{
  NS_ENSURE_STATE(mWindow);
  nsCOMPtr<nsIWidget> self(this);
  NativeWindow::CallbackScope scope(mWindow);
  if (aShow)
    mWindow->show();
  else
    mWindow->hide();
  return NS_OK;
}

NS_IMETHODIMP
nsFltkWidget::ConstrainPosition(PRBool aAllowSlop, PRInt32* aX, PRInt32* aY)
{
  if (mWindowType == eWindowType_child)
    return NS_OK;
  int left, top, width, height;
  Fl::screen_work_area(left, top, width, height,
                       Fl::screen_num(*aX, *aY, mBounds.width, mBounds.height));
  int visibleWidth = aAllowSlop ? PR_MIN(20, mBounds.width) : mBounds.width;
  int visibleHeight = aAllowSlop ? PR_MIN(20, mBounds.height) : mBounds.height;
  int minX = aAllowSlop ? left + visibleWidth - mBounds.width : left;
  int maxX = PR_MAX(minX, left + width - visibleWidth);
  int maxY = PR_MAX(top, top + height - visibleHeight);
  *aX = PR_MIN(PR_MAX(*aX, minX), maxX);
  *aY = PR_MIN(PR_MAX(*aY, top), maxY);
  return NS_OK;
}

NS_IMETHODIMP
nsFltkWidget::Resize(PRInt32 aX, PRInt32 aY, PRInt32 aWidth, PRInt32 aHeight,
                     PRBool aRepaint)
{
  NS_ENSURE_STATE(mWindow);
  nsCOMPtr<nsIWidget> self(this);
  NativeWindow::CallbackScope scope(mWindow);
  mWindow->resize(aX, aY, PR_MAX(1, aWidth), PR_MAX(1, aHeight));
  if (aRepaint && mWindow)
    mWindow->redraw();
  return NS_OK;
}

void
nsFltkWidget::NativeResized(const nsRect& aRect)
{
  bool sizeChanged = mBounds.width != aRect.width || mBounds.height != aRect.height;
  mBounds = aRect;
  if (sizeChanged) {
    nsRect client(0, 0, aRect.width, aRect.height);
    nsSizeEvent event(PR_TRUE, NS_SIZE, this);
    event.windowSize = &client;
    event.mWinWidth = client.width;
    event.mWinHeight = client.height;
    nsEventStatus status;
    DispatchEvent(&event, status);
  }
}

NS_IMETHODIMP
nsFltkWidget::SetModal(PRBool aModal)
{
  NS_ENSURE_STATE(mWindow);
  if (static_cast<bool>(mWindow->modal()) == static_cast<bool>(aModal))
    return NS_OK;

  nsCOMPtr<nsIWidget> self(this);
  NativeWindow::CallbackScope scope(mWindow);
  bool wasShown = mWindow->shown();
  // FLTK applies the modal flag when it maps the window.
  if (wasShown)
    mWindow->hide();
  if (mWindow) {
    mWindow->clear_modal_states();
    if (aModal)
      mWindow->set_modal();
    if (wasShown)
      mWindow->show();
  }
  return NS_OK;
}

NS_IMETHODIMP
nsFltkWidget::Enable(PRBool aEnabled)
{
  NS_ENSURE_STATE(mWindow);
  nsCOMPtr<nsIWidget> self(this);
  NativeWindow::CallbackScope scope(mWindow);
  if (aEnabled)
    mWindow->activate();
  else
    mWindow->deactivate();
  return NS_OK;
}

NS_IMETHODIMP
nsFltkWidget::SetFocus(PRBool aRaise)
{
  NS_ENSURE_STATE(mWindow);
  nsCOMPtr<nsIWidget> self(this);
  NativeWindow::CallbackScope scope(mWindow);
  if (aRaise && mWindow->shown())
    mWindow->show();
  if (mWindow)
    mWindow->take_focus();
  return NS_OK;
}

NS_IMETHODIMP
nsFltkWidget::SetTitle(const nsAString& aTitle)
{
  NS_ENSURE_STATE(mWindow);
  mWindow->copy_label(NS_ConvertUTF16toUTF8(aTitle).get());
  return NS_OK;
}

NS_IMETHODIMP
nsFltkWidget::SetCursor(nsCursor aCursor)
{
  NS_ENSURE_ARG(aCursor >= eCursor_standard && aCursor < eCursorCount);
  if (aCursor != mCursor && mWindow)
    mWindow->default_cursor(FltkCursor(aCursor));
  return nsBaseWidget::SetCursor(aCursor);
}

NS_IMETHODIMP
nsFltkWidget::WidgetToScreen(const nsRect& aSource, nsRect& aResult)
{
  NS_ENSURE_STATE(mWindow);
  aResult = aSource;
  aResult.MoveBy(mWindow->x_root(), mWindow->y_root());
  return NS_OK;
}

NS_IMETHODIMP
nsFltkWidget::ScreenToWidget(const nsRect& aSource, nsRect& aResult)
{
  NS_ENSURE_STATE(mWindow);
  aResult = aSource;
  aResult.MoveBy(-mWindow->x_root(), -mWindow->y_root());
  return NS_OK;
}

void*
nsFltkWidget::GetNativeData(PRUint32 aType)
{
  if (!mWindow)
    return nsnull;

  switch (aType) {
    case NS_NATIVE_WIDGET:
      // Native Create accepts Fl_Window handles created by this backend.
      return static_cast<Fl_Window*>(mWindow);
    case NS_NATIVE_WINDOW:
      return mWindow->shown() ? reinterpret_cast<void*>(fl_xid(mWindow)) : nsnull;
    case NS_NATIVE_DISPLAY:
      return fl_display;
    default:
      return nsnull;
  }
}

NS_IMETHODIMP
nsFltkWidget::Invalidate(PRBool aSync)
{
  return Invalidate(nsRect(0, 0, mBounds.width, mBounds.height), aSync);
}

NS_IMETHODIMP
nsFltkWidget::Invalidate(const nsRect& aRect, PRBool aSync)
{
  NS_ENSURE_STATE(mWindow);
  nsRect damage;
  damage.IntersectRect(aRect, nsRect(0, 0, mBounds.width, mBounds.height));
  if (!damage.IsEmpty())
    mWindow->damage(FL_DAMAGE_EXPOSE, damage.x, damage.y, damage.width, damage.height);
  return aSync ? Update() : NS_OK;
}

NS_IMETHODIMP
nsFltkWidget::InvalidateRegion(const nsIRegion* aRegion, PRBool aSync)
{
  NS_ENSURE_ARG_POINTER(aRegion);
  nsRect bounds;
  const_cast<nsIRegion*>(aRegion)->GetBoundingBox(&bounds.x, &bounds.y, &bounds.width, &bounds.height);
  return Invalidate(bounds, aSync);
}

NS_IMETHODIMP
nsFltkWidget::GetFltkDrawingSurface(nsIFltkDrawingSurface** aSurface)
{
  NS_ENSURE_ARG_POINTER(aSurface);
  *aSurface = nsnull;
  NS_ENSURE_STATE(mWindow);

  PRUint32 width = 0, height = 0;
  if (mSurface)
    mSurface->GetDimensions(&width, &height);
  if (width != static_cast<PRUint32>(mBounds.width) ||
      height != static_cast<PRUint32>(mBounds.height)) {
    static const nsCID kSurfaceCID = NS_FLTKDRAWINGSURFACE_CID;
    nsresult rv;
    nsCOMPtr<nsIFltkDrawingSurface> replacement = do_CreateInstance(kSurfaceCID, &rv);
    NS_ENSURE_SUCCESS(rv, rv);
    rv = replacement->Init(mBounds.width, mBounds.height, PR_FALSE);
    NS_ENSURE_SUCCESS(rv, rv);
    mSurface = replacement;
  }
  NS_ADDREF(*aSurface = mSurface);
  return NS_OK;
}

void
nsFltkWidget::NativePaint(const nsRect& aRect)
{
  nsCOMPtr<nsIWidget> self(this);
  nsCOMPtr<nsIRenderingContext> context = dont_AddRef(GetRenderingContext());
  if (!context)
    return;

  static NS_DEFINE_CID(kRegionCID, NS_REGION_CID);
  nsCOMPtr<nsIRegion> clip = do_CreateInstance(kRegionCID);
  if (!clip || NS_FAILED(clip->Init()))
    return;
  clip->SetTo(aRect.x, aRect.y, aRect.width, aRect.height);
  if (NS_FAILED(context->SetClipRegion(*clip, nsClipCombine_kReplace)))
    return;

  nsCOMPtr<nsIFltkDrawingSurface> surface = mSurface;
  const nsRect initialBounds = mBounds;
  nsRect damage(aRect);
  nsPaintEvent event(PR_TRUE, NS_PAINT, this);
  event.rect = &damage;
  event.renderingContext = context;
  nsEventStatus status;
  DispatchEvent(&event, status);
  if (mWindow && surface && surface == mSurface &&
      initialBounds.width == mBounds.width && initialBounds.height == mBounds.height)
    surface->Present(aRect);
}

NS_IMETHODIMP
nsFltkWidget::Update()
{
  Fl::flush();
  return NS_OK;
}

NS_IMETHODIMP
nsFltkWidget::DispatchEvent(nsGUIEvent* aEvent, nsEventStatus& aStatus)
{
  nsCOMPtr<nsIWidget> self(this);
  aEvent->time = PR_IntervalToMilliseconds(PR_IntervalNow());
  aEvent->refPoint = aEvent->point;
  aStatus = mEventCallback ? mEventCallback(aEvent) : nsEventStatus_eIgnore;
  return NS_OK;
}

void
nsFltkWidget::DispatchSimpleEvent(PRUint32 aMessage)
{
  nsGUIEvent event(PR_TRUE, aMessage, this);
  nsEventStatus status;
  DispatchEvent(&event, status);
}

void
SetInputState(nsInputEvent& aEvent)
{
  aEvent.point.MoveTo(Fl::event_x(), Fl::event_y());
  aEvent.isShift = Fl::event_shift() != 0;
  aEvent.isControl = Fl::event_ctrl() != 0;
  aEvent.isAlt = Fl::event_alt() != 0;
  aEvent.isMeta = (Fl::event_state() & FL_META) != 0;
}

PRUint32
KeyCode(int aKey)
{
  if (aKey >= 'a' && aKey <= 'z')
    return aKey - 'a' + NS_VK_A;
  if (aKey >= '0' && aKey <= '9')
    return aKey - '0' + NS_VK_0;
  if (aKey >= FL_F + 1 && aKey <= FL_F + 24)
    return aKey - FL_F - 1 + NS_VK_F1;
  if (aKey >= FL_KP + '0' && aKey <= FL_KP + '9')
    return aKey - FL_KP - '0' + NS_VK_NUMPAD0;

  switch (aKey) {
    case FL_BackSpace: return NS_VK_BACK;
    case FL_Tab: return NS_VK_TAB;
    case FL_Enter: case FL_KP_Enter: return NS_VK_RETURN;
    case FL_Escape: return NS_VK_ESCAPE;
    case FL_Home: return NS_VK_HOME;
    case FL_End: return NS_VK_END;
    case FL_Left: return NS_VK_LEFT;
    case FL_Right: return NS_VK_RIGHT;
    case FL_Up: return NS_VK_UP;
    case FL_Down: return NS_VK_DOWN;
    case FL_Page_Up: return NS_VK_PAGE_UP;
    case FL_Page_Down: return NS_VK_PAGE_DOWN;
    case FL_Insert: return NS_VK_INSERT;
    case FL_Delete: return NS_VK_DELETE;
    case FL_Shift_L: case FL_Shift_R: return NS_VK_SHIFT;
    case FL_Control_L: case FL_Control_R: return NS_VK_CONTROL;
    case FL_Alt_L: case FL_Alt_R: return NS_VK_ALT;
    case FL_Meta_L: case FL_Meta_R: return NS_VK_META;
    case ' ': return NS_VK_SPACE;
    case ';': return NS_VK_SEMICOLON;
    case '=': return NS_VK_EQUALS;
    case ',': return NS_VK_COMMA;
    case '.': return NS_VK_PERIOD;
    case '/': return NS_VK_SLASH;
    case '`': return NS_VK_BACK_QUOTE;
    case '[': return NS_VK_OPEN_BRACKET;
    case '\\': return NS_VK_BACK_SLASH;
    case ']': return NS_VK_CLOSE_BRACKET;
    case '\'': return NS_VK_QUOTE;
    default: return 0;
  }
}

void
nsFltkWidget::DispatchCommittedText(const nsACString& aText)
{
  NS_ConvertUTF8toUTF16 text(aText);
  nsCompositionEvent start(PR_TRUE, NS_COMPOSITION_START, this);
  nsTextEvent input(PR_TRUE, NS_TEXT_TEXT, this);
  nsCompositionEvent end(PR_TRUE, NS_COMPOSITION_END, this);
  SetInputState(start);
  SetInputState(input);
  SetInputState(end);
  input.theText = text.get();

  nsEventStatus status;
  DispatchEvent(&start, status);
  if (mWindow)
    DispatchEvent(&input, status);
  if (mWindow)
    DispatchEvent(&end, status);
}

int
nsFltkWidget::HandleKey(int aEvent)
{
  int key = Fl::event_key();
  // XIM can deliver committed UTF-8 without an accompanying key symbol.
  // Send the entire commit to Gecko's editor in one composition.
  int deleteBytes = 0;
  if (aEvent == FL_KEYBOARD && !key && Fl::event_length() > 0 &&
      Fl::compose(deleteBytes) && !deleteBytes) {
    nsCString text;
    text.Assign(Fl::event_text(), Fl::event_length());
    DispatchCommittedText(text);
    return 1;
  }

  nsKeyEvent event(PR_TRUE, aEvent == FL_KEYUP ? NS_KEY_UP : NS_KEY_DOWN, this);
  SetInputState(event);
  event.keyCode = KeyCode(key);

  // Nested event loops can replace FLTK's event buffer during dispatch.
  nsCString text;
  if (aEvent != FL_KEYUP && Fl::event_length())
    text.Assign(Fl::event_text(), Fl::event_length());
  nsEventStatus status;
  DispatchEvent(&event, status);
  if (aEvent == FL_KEYUP || !mWindow)
    return 1;

  nsKeyEvent press(PR_TRUE, NS_KEY_PRESS, this);
  press.point = event.point;
  press.isShift = event.isShift;
  press.isAlt = event.isAlt;
  press.isControl = event.isControl;
  press.isMeta = event.isMeta;
  if (status == nsEventStatus_eConsumeNoDefault)
    press.flags |= NS_EVENT_FLAG_NO_DEFAULT;

  const char* cursor = text.get();
  const char* end = cursor + text.Length();
  bool sentText = false;
  while (cursor < end && mWindow) {
    int length;
    unsigned character = fl_utf8decode(cursor, end, &length);
    if (length <= 0)
      break;
    cursor += length;
    if (character < ' ' || character == 127)
      continue;
    press.charCode = character;
    press.isChar = PR_TRUE;
    // Use a fresh event for each character, since DOM dispatch mutates it.
    nsKeyEvent characterEvent(press);
    DispatchEvent(&characterEvent, status);
    sentText = true;
  }
  if (!sentText && mWindow &&
      event.keyCode != NS_VK_SHIFT && event.keyCode != NS_VK_CONTROL &&
      event.keyCode != NS_VK_ALT && event.keyCode != NS_VK_META) {
    if (event.isControl && key >= 'a' && key <= 'z') {
      press.charCode = event.isShift ? key - 'a' + 'A' : key;
      press.isChar = PR_TRUE;
    } else {
      press.keyCode = event.keyCode;
    }
    DispatchEvent(&press, status);
  }
  return 1;
}

int
nsFltkWidget::HandleInput(int aEvent)
{
  nsCOMPtr<nsIWidget> self(this);
  nsEventStatus status;
  PRUint32 message;

  switch (aEvent) {
    case FL_DND_ENTER:
    case FL_DND_DRAG:
    case FL_DND_LEAVE:
    case FL_DND_RELEASE:
    case FL_PASTE:
      return HandleFltkDropEvent(this, mWindow, aEvent);
    case FL_FOCUS:
      DispatchSimpleEvent(NS_GOTFOCUS);
      if (mWindow && mWindowType != eWindowType_child)
        DispatchSimpleEvent(NS_ACTIVATE);
      return 1;
    case FL_UNFOCUS:
      CancelIMEComposition();
      DispatchSimpleEvent(NS_LOSTFOCUS);
      if (mWindow && mWindowType != eWindowType_child)
        DispatchSimpleEvent(NS_DEACTIVATE);
      return 1;
    case FL_KEYBOARD:
    case FL_KEYUP:
      return HandleKey(aEvent);
    case FL_MOUSEWHEEL: {
      nsMouseScrollEvent event(PR_TRUE, NS_MOUSE_SCROLL, this);
      SetInputState(event);
      nsMouseScrollEvent horizontal(event);
      int dx = Fl::event_dx(), dy = Fl::event_dy();
      if (dy) {
        event.scrollFlags = nsMouseScrollEvent::kIsVertical;
        event.delta = dy * 3;
        DispatchEvent(&event, status);
      }
      if (dx && mWindow) {
        horizontal.scrollFlags = nsMouseScrollEvent::kIsHorizontal;
        horizontal.delta = dx * 3;
        DispatchEvent(&horizontal, status);
      }
      return 1;
    }
    case FL_ENTER: message = NS_MOUSE_ENTER; break;
    case FL_LEAVE: message = NS_MOUSE_EXIT; break;
    case FL_MOVE:
    case FL_DRAG: message = NS_MOUSE_MOVE; break;
    case FL_PUSH:
    case FL_RELEASE: {
      bool down = aEvent == FL_PUSH;
      switch (Fl::event_button()) {
        case FL_LEFT_MOUSE:
          message = down ? NS_MOUSE_LEFT_BUTTON_DOWN : NS_MOUSE_LEFT_BUTTON_UP;
          break;
        case FL_MIDDLE_MOUSE:
          message = down ? NS_MOUSE_MIDDLE_BUTTON_DOWN : NS_MOUSE_MIDDLE_BUTTON_UP;
          break;
        case FL_RIGHT_MOUSE:
          message = down ? NS_MOUSE_RIGHT_BUTTON_DOWN : NS_MOUSE_RIGHT_BUTTON_UP;
          break;
        default:
          return 0;
      }
      break;
    }
    default:
      return 0;
  }

  nsMouseEvent event(PR_TRUE, message, this, nsMouseEvent::eReal);
  SetInputState(event);
  if (aEvent == FL_PUSH || aEvent == FL_RELEASE)
    event.clickCount = Fl::event_clicks() + 1;
  if (aEvent == FL_PUSH)
    mWindow->take_focus();
  if (!mWindow)
    return 1;
  DispatchEvent(&event, status);
  if (message == NS_MOUSE_RIGHT_BUTTON_DOWN && mWindow &&
      status != nsEventStatus_eConsumeNoDefault) {
    nsMouseEvent contextMenu(PR_TRUE, NS_CONTEXTMENU, this, nsMouseEvent::eReal);
    contextMenu.point = event.refPoint;
    contextMenu.isShift = event.isShift;
    contextMenu.isControl = event.isControl;
    contextMenu.isAlt = event.isAlt;
    contextMenu.isMeta = event.isMeta;
    DispatchEvent(&contextMenu, status);
  }
  return 1;
}

NS_GENERIC_FACTORY_CONSTRUCTOR(nsFltkToolkit)
NS_GENERIC_FACTORY_CONSTRUCTOR(nsFltkWidget)

NS_GENERIC_FACTORY_CONSTRUCTOR(nsClipboardHelper)
NS_GENERIC_FACTORY_CONSTRUCTOR(nsHTMLFormatConverter)
NS_GENERIC_FACTORY_CONSTRUCTOR(nsTransferable)

const nsModuleComponentInfo kComponents[] = {
  { "FLTK Clipboard", NS_CLIPBOARD_CID, "@mozilla.org/widget/clipboard;1", CreateFltkClipboard },
  { "FLTK Drag Service", NS_DRAGSERVICE_CID, "@mozilla.org/widget/dragservice;1", CreateFltkDragService },
  { "Clipboard Helper", NS_CLIPBOARDHELPER_CID, "@mozilla.org/widget/clipboardhelper;1", nsClipboardHelperConstructor },
  { "HTML Format Converter", NS_HTMLFORMATCONVERTER_CID, "@mozilla.org/widget/htmlformatconverter;1", nsHTMLFormatConverterConstructor },
  { "Transferable", NS_TRANSFERABLE_CID, "@mozilla.org/widget/transferable;1", nsTransferableConstructor },
  { "FLTK Look and Feel", NS_LOOKANDFEEL_CID, "@mozilla.org/widget/lookandfeel;1", CreateFltkLookAndFeel },
  { "FLTK App Shell", NS_APPSHELL_CID, "@mozilla.org/widget/appshell/fltk;1", CreateFltkAppShell },
  { "FLTK Toolkit", NS_TOOLKIT_CID, "@mozilla.org/widget/toolkit/fltk;1", nsFltkToolkitConstructor },
  { "FLTK Window", NS_WINDOW_CID, "@mozilla.org/widgets/window/fltk;1", nsFltkWidgetConstructor },
  { "FLTK Child Window", NS_CHILD_CID, "@mozilla.org/widgets/child_window/fltk;1", nsFltkWidgetConstructor }
};

} // namespace

NS_METHOD
NS_GetCurrentToolkit(nsIToolkit** aToolkit)
{
  NS_ENSURE_ARG_POINTER(aToolkit);
  *aToolkit = nsnull;
  nsresult rv = EnsureFltkUIThread();
  NS_ENSURE_SUCCESS(rv, rv);

  // This toolkit has no per-thread state beyond the FLTK UI thread itself.
  nsIToolkit* toolkit = new nsFltkToolkit();
  NS_ENSURE_TRUE(toolkit, NS_ERROR_OUT_OF_MEMORY);
  NS_ADDREF(toolkit);
  *aToolkit = toolkit;
  return NS_OK;
}

NS_IMPL_NSGETMODULE(nsWidgetFltkModule, kComponents)
