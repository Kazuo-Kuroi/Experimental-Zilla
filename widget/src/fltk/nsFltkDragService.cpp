/* SPDX-License-Identifier: MPL-1.1 */

#include "nsBaseDragService.h"
#include "nsComponentManagerUtils.h"
#include "nsIGenericFactory.h"
#include "nsGUIEvent.h"
#include "nsIWidget.h"
#include "nsIClipboard.h"
#include "nsIClipboardHelper.h"
#include "nsServiceManagerUtils.h"
#include "nsISupportsPrimitives.h"
#include "nsString.h"
#include "nsTArray.h"
#include "nsWeakReference.h"

#include <FL/Fl.H>
#include <FL/Fl_Window.H>
#include <FL/x.H>
#include <string.h>

namespace {

const char kDragContract[] = "@mozilla.org/widget/dragservice;1";

#define NS_IFLTKDROP_IID \
  { 0xe77e58ca, 0xfd97, 0x46c1, { 0x8f, 0x23, 0xa7, 0x11, 0xf4, 0xfe, 0x35, 0x0a } }

class nsIFltkDrop : public nsISupports
{
public:
  NS_DEFINE_STATIC_IID_ACCESSOR(NS_IFLTKDROP_IID)
  virtual int Handle(nsIWidget* aWidget, Fl_Window* aWindow, int aEvent) = 0;
};

class nsFltkDragService : public nsBaseDragService, public nsIFltkDrop
{
public:
  nsFltkDragService() : mPending(false), mOutgoing(false), mGeneration(0) {}
  virtual ~nsFltkDragService() { Fl::remove_timeout(Expire, this); }

  NS_DECL_ISUPPORTS_INHERITED
  NS_IMETHOD InvokeDragSession(nsIDOMNode* aNode, nsISupportsArray* aTransferables,
                               nsIScriptableRegion* aRegion, PRUint32 aActions);
  NS_IMETHOD EndDragSession();
  NS_IMETHOD GetNumDropItems(PRUint32* aCount);
  NS_IMETHOD GetData(nsITransferable* aTransferable, PRUint32 aIndex);
  NS_IMETHOD IsDataFlavorSupported(const char* aFlavor, PRBool* aSupported);
  virtual int Handle(nsIWidget* aWidget, Fl_Window* aWindow, int aEvent);

private:
  void Notify(nsIWidget* aTarget, PRUint32 aMessage);
  void Leave();
  bool Decode(const char* aData, PRUint32 aLength, bool aURIs);
  static void Expire(void* aData);

  nsWeakPtr mTarget;
  nsPoint mPoint;
  struct Item
  {
    nsCString text;
    bool isURL;
  };
  nsTArray<Item> mItems;
  bool mPending;
  bool mOutgoing;
  PRUint32 mGeneration;
};

NS_IMPL_ISUPPORTS_INHERITED1(nsFltkDragService, nsBaseDragService, nsIFltkDrop)
NS_GENERIC_FACTORY_CONSTRUCTOR(nsFltkDragService)

bool
ReadDragText(nsITransferable* aTransferable, nsString& aText, bool& aIsURL)
{
  const char* const flavors[] = { kURLDataMime, kURLMime, kUnicodeMime };
  for (PRUint32 i = 0; i < sizeof(flavors) / sizeof(flavors[0]); ++i) {
    nsCOMPtr<nsISupports> data;
    PRUint32 length;
    if (NS_FAILED(aTransferable->GetTransferData(flavors[i], getter_AddRefs(data), &length)))
      continue;
    nsCOMPtr<nsISupportsString> value = do_QueryInterface(data);
    if (!value || NS_FAILED(value->GetData(aText)) || aText.IsEmpty())
      continue;
    if (!strcmp(flavors[i], kURLMime)) {
      PRInt32 newline = aText.FindChar('\n');
      if (newline >= 0)
        aText.Truncate(newline);
    }
    if (!aText.IsEmpty()) {
      aIsURL = !strcmp(flavors[i], kURLDataMime) || !strcmp(flavors[i], kURLMime);
      return true;
    }
  }
  return false;
}

NS_IMETHODIMP
nsFltkDragService::InvokeDragSession(nsIDOMNode* aNode, nsISupportsArray* aTransferables,
                                    nsIScriptableRegion* aRegion, PRUint32 aActions)
{
  NS_ENSURE_ARG_POINTER(aTransferables);
  NS_ENSURE_STATE(!mOutgoing && !mDoingDrag && Fl::first_window() && Fl::pushed());
  NS_ENSURE_TRUE(aActions & DRAGDROP_ACTION_COPY, NS_ERROR_NOT_IMPLEMENTED);

  PRUint32 count = 0;
  aTransferables->Count(&count);
  nsAutoString text;
  nsTArray<Item> items;
  for (PRUint32 i = 0; i < count; ++i) {
    nsCOMPtr<nsISupports> item = dont_AddRef(aTransferables->ElementAt(i));
    nsCOMPtr<nsITransferable> transferable = do_QueryInterface(item);
    nsAutoString value;
    bool isURL;
    if (transferable && ReadDragText(transferable, value, isURL)) {
      Item* entry = items.AppendElement();
      NS_ENSURE_TRUE(entry, NS_ERROR_OUT_OF_MEMORY);
      CopyUTF16toUTF8(value, entry->text);
      entry->isURL = isURL;
      if (!text.IsEmpty())
        text.Append(PRUnichar('\n'));
      text.Append(value);
    }
  }
  NS_ENSURE_TRUE(!text.IsEmpty(), NS_ERROR_NOT_AVAILABLE);

  nsresult rv;
  nsCOMPtr<nsIClipboardHelper> clipboard =
    do_GetService("@mozilla.org/widget/clipboardhelper;1", &rv);
  NS_ENSURE_SUCCESS(rv, rv);
  rv = nsBaseDragService::InvokeDragSession(aNode, aTransferables, aRegion, aActions);
  NS_ENSURE_SUCCESS(rv, rv);
  rv = StartDragSession();
  NS_ENSURE_SUCCESS(rv, rv);

  // FLTK 1.3 reads the outgoing text from the PRIMARY buffer. Publish it
  // through Gecko's clipboard service so its native ownership cache stays
  // in sync. CLIPBOARD is independent.
  if (!mItems.AppendElements(items)) {
    EndDragSession();
    return NS_ERROR_OUT_OF_MEMORY;
  }
  mOutgoing = true;
  mDragAction = DRAGDROP_ACTION_COPY;
  rv = clipboard->CopyStringToClipboard(text, nsIClipboard::kSelectionClipboard);
  if (NS_SUCCEEDED(rv) && mDoingDrag && Fl::first_window() && Fl::pushed())
    Fl::dnd();
  mOutgoing = false;
  if (mDoingDrag)
    Leave();
  return rv;
}

NS_IMETHODIMP
nsFltkDragService::EndDragSession()
{
  Fl::remove_timeout(Expire, this);
  mTarget = nsnull;
  mPending = false;
  mItems.Clear();
  ++mGeneration;
  return nsBaseDragService::EndDragSession();
}

NS_IMETHODIMP
nsFltkDragService::GetNumDropItems(PRUint32* aCount)
{
  NS_ENSURE_ARG_POINTER(aCount);
  *aCount = mItems.Length();
  return NS_OK;
}

NS_IMETHODIMP
nsFltkDragService::IsDataFlavorSupported(const char* aFlavor, PRBool* aSupported)
{
  NS_ENSURE_ARG_POINTER(aFlavor);
  NS_ENSURE_ARG_POINTER(aSupported);
  *aSupported = mDoingDrag && !strcmp(aFlavor, kUnicodeMime);
  if (mDoingDrag && !strcmp(aFlavor, kURLDataMime)) {
    for (PRUint32 i = 0; i < mItems.Length() && !*aSupported; ++i)
      *aSupported = mItems[i].isURL;
  }
  return NS_OK;
}

NS_IMETHODIMP
nsFltkDragService::GetData(nsITransferable* aTransferable, PRUint32 aIndex)
{
  NS_ENSURE_ARG_POINTER(aTransferable);
  NS_ENSURE_TRUE(aIndex < mItems.Length(), NS_ERROR_NOT_AVAILABLE);
  nsCOMPtr<nsISupportsArray> flavors;
  nsresult rv = aTransferable->FlavorsTransferableCanImport(getter_AddRefs(flavors));
  NS_ENSURE_SUCCESS(rv, rv);
  PRUint32 count = 0;
  flavors->Count(&count);
  for (PRUint32 i = 0; i < count; ++i) {
    nsCOMPtr<nsISupports> item = dont_AddRef(flavors->ElementAt(i));
    nsCOMPtr<nsISupportsCString> flavor = do_QueryInterface(item);
    nsCAutoString name;
    PRBool supported = PR_FALSE;
    if (!flavor || NS_FAILED(flavor->GetData(name)) ||
        NS_FAILED(IsDataFlavorSupported(name.get(), &supported)) || !supported ||
        (name.EqualsLiteral(kURLDataMime) && !mItems[aIndex].isURL))
      continue;

    NS_ConvertUTF8toUTF16 text(mItems[aIndex].text);
    nsCOMPtr<nsISupportsString> value = do_CreateInstance("@mozilla.org/supports-string;1", &rv);
    NS_ENSURE_SUCCESS(rv, rv);
    rv = value->SetData(text);
    NS_ENSURE_SUCCESS(rv, rv);
    return aTransferable->SetTransferData(name.get(), value, text.Length() * sizeof(PRUnichar));
  }
  return NS_ERROR_NOT_AVAILABLE;
}

bool
nsFltkDragService::Decode(const char* aData, PRUint32 aLength, bool aURIs)
{
  if (!aURIs) {
    Item* entry = mItems.AppendElement();
    if (!entry)
      return false;
    entry->text.Assign(aData, aLength);
    entry->isURL = false;
    return true;
  }

  // text/uri-list uses CRLF and allows comments on lines starting with '#'.
  const char* end = aData + aLength;
  while (aData < end) {
    const char* newline = static_cast<const char*>(memchr(aData, '\n', end - aData));
    const char* next = newline ? newline + 1 : end;
    const char* lineEnd = newline ? newline : end;
    if (lineEnd > aData && lineEnd[-1] == '\r')
      --lineEnd;
    if (lineEnd > aData && *aData != '#') {
      Item* entry = mItems.AppendElement();
      if (!entry)
        return false;
      entry->text.Assign(aData, static_cast<PRUint32>(lineEnd - aData));
      entry->isURL = true;
    }
    aData = next;
  }
  return !mItems.IsEmpty();
}

void
nsFltkDragService::Notify(nsIWidget* aTarget, PRUint32 aMessage)
{
  nsMouseEvent event(PR_TRUE, aMessage, aTarget, nsMouseEvent::eReal);
  event.point = mPoint;
  event.isShift = Fl::event_shift() != 0;
  event.isControl = Fl::event_ctrl() != 0;
  event.isAlt = Fl::event_alt() != 0;
  event.isMeta = (Fl::event_state() & FL_META) != 0;
  nsEventStatus status;
  aTarget->DispatchEvent(&event, status);
}

void
nsFltkDragService::Leave()
{
  nsCOMPtr<nsIWidget> target = do_QueryReferent(mTarget);
  mTarget = nsnull;
  const PRUint32 generation = ++mGeneration;
  if (target && target->GetNativeData(NS_NATIVE_WIDGET))
    Notify(target, NS_DRAGDROP_EXIT);
  if (mGeneration == generation && !mOutgoing)
    EndDragSession();
}

void
nsFltkDragService::Expire(void* aData)
{
  nsFltkDragService* service = static_cast<nsFltkDragService*>(aData);
  nsCOMPtr<nsIDragService> self = service;
  service->Leave();
}

int
nsFltkDragService::Handle(nsIWidget* aWidget, Fl_Window* aWindow, int aEvent)
{
  if (mOutgoing && !mDoingDrag)
    return 0;
  nsCOMPtr<nsIWidget> target = do_QueryReferent(mTarget);
  if (aEvent == FL_DND_ENTER) {
    if (mDoingDrag)
      Leave();
    return 1;
  }
  if (aEvent == FL_DND_LEAVE) {
    if (mDoingDrag)
      Leave();
    return 1;
  }
  if (aEvent == FL_DND_DRAG && target != aWidget) {
    if (mDoingDrag)
      Leave();
    if (!aWidget->GetNativeData(NS_NATIVE_WIDGET) ||
        (mOutgoing ? !mDoingDrag : NS_FAILED(StartDragSession())))
      return 0;
    mTarget = do_GetWeakReference(aWidget);
    mDragAction = DRAGDROP_ACTION_COPY;
  } else if (target != aWidget) {
    return 0;
  }

  if (aEvent == FL_PASTE) {
    if (mOutgoing)
      return 0; // Local drops already used the Gecko transfer data on release.
    // The native drop is delivered asynchronously as an XdndSelection reply.
    // A normal clipboard paste must never be mistaken for a drop.
    const XEvent* native = fl_xevent;
    if (!mPending || !native || native->type != SelectionNotify ||
        native->xselection.selection != XInternAtom(fl_display, "XdndSelection", False))
      return 0;
    mPending = false;
    Fl::remove_timeout(Expire, this);
    const PRUint32 generation = mGeneration;
    const char* text = Fl::event_text();
    const int length = Fl::event_length();
    bool uriList = native->xselection.target == XInternAtom(fl_display, "text/uri-list", False);
    if (text && length > 0 && Decode(text, length, uriList)) {
      mCanDrop = PR_FALSE;
      Notify(aWidget, NS_DRAGDROP_OVER);
      if (mGeneration != generation)
        return 1;
      if (mCanDrop) {
        Notify(aWidget, NS_DRAGDROP_DROP);
        if (mGeneration == generation)
          EndDragSession();
        return 1;
      }
    }
    Leave();
    return 0;
  }

  mPoint.MoveTo(Fl::event_x_root() - aWindow->x_root(),
                Fl::event_y_root() - aWindow->y_root());
  mCanDrop = PR_FALSE;
  const PRUint32 generation = mGeneration;
  Notify(aWidget, NS_DRAGDROP_OVER);
  if (generation != mGeneration)
    return 0;
  if (!aWidget->GetNativeData(NS_NATIVE_WIDGET)) {
    Leave();
    return 0;
  }
  if (aEvent == FL_DND_RELEASE) {
    if (!mCanDrop) {
      Leave();
      return 0;
    }
    if (mOutgoing) {
      // FLTK dispatches local drops synchronously. Keep the source document
      // and drag data available to Gecko throughout its drop callback.
      mTarget = nsnull;
      ++mGeneration;
      Notify(aWidget, NS_DRAGDROP_DROP);
      return 1;
    }
    mPending = true;
    Fl::add_timeout(1.0, Expire, this);
  }
  return mCanDrop;
}

} // namespace

NS_IMETHODIMP
CreateFltkDragService(nsISupports* aOuter, REFNSIID aIID, void** aResult)
{
  return nsFltkDragServiceConstructor(aOuter, aIID, aResult);
}

int
HandleFltkDropEvent(nsIWidget* aWidget, Fl_Window* aWindow, int aEvent)
{
  nsCOMPtr<nsIFltkDrop> service = do_GetService(kDragContract);
  return service ? service->Handle(aWidget, aWindow, aEvent) : 0;
}
