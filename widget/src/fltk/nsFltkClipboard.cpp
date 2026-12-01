/* SPDX-License-Identifier: MPL-1.1 */

#include "nsCOMPtr.h"
#include "nsComponentManagerUtils.h"
#include "nsIClipboard.h"
#include "nsIClipboardOwner.h"
#include "nsIGenericFactory.h"
#include "nsISupportsPrimitives.h"
#include "nsString.h"
#include "prinrval.h"

#include <FL/Fl.H>
#include <FL/x.H>
#include <X11/Xatom.h>
#include <errno.h>
#include <poll.h>

nsresult EnsureFltkUIThread();

namespace {

const unsigned long kMaxSelectionBytes = 64 * 1024 * 1024;
const PRIntervalTime kSelectionTimeout = PR_MillisecondsToInterval(500);

Atom
SelectionAtom(int aIndex)
{
  return aIndex == 0 ? XA_PRIMARY : XInternAtom(fl_display, "CLIPBOARD", False);
}

struct SelectionEvent
{
  Window window;
  Atom atom;
  int type;
};

Bool
MatchesSelectionEvent(Display*, XEvent* aEvent, XPointer aData)
{
  const SelectionEvent& match = *reinterpret_cast<SelectionEvent*>(aData);
  if (aEvent->type != match.type)
    return False;
  if (match.type == SelectionNotify)
    return aEvent->xselection.requestor == match.window &&
           aEvent->xselection.selection == match.atom;
  return aEvent->xproperty.window == match.window &&
         aEvent->xproperty.atom == match.atom &&
         aEvent->xproperty.state == PropertyNewValue;
}

// Gecko's clipboard API is synchronous. Request on a fresh X window so a
// timeout cannot leave FLTK holding a pointer to an expired paste receiver.
// Consume only this request's events, without reentering Gecko's event loop.
class XSelectionReader
{
public:
  explicit XSelectionReader(Atom aSelection)
    : mWindow(XCreateSimpleWindow(fl_display, DefaultRootWindow(fl_display),
                                  0, 0, 1, 1, 0, 0, 0)),
      mSelection(aSelection),
      mProperty(XInternAtom(fl_display, "_RETROZILLA_FLTK_SELECTION", False)),
      mStarted(PR_IntervalNow())
  {
    XSelectInput(fl_display, mWindow, PropertyChangeMask);
  }

  ~XSelectionReader()
  {
    XDestroyWindow(fl_display, mWindow);
  }

  bool Convert(Atom aTarget);
  bool ReadText(Atom aTarget, nsCString& aText);
  bool ContainsText(Atom aUTF8);

private:
  bool Wait(int aType, Atom aAtom, XEvent& aEvent);
  bool ReadProperty(Atom& aType, int& aFormat, unsigned long& aCount,
                    unsigned char*& aData);

  Window mWindow;
  Atom mSelection;
  Atom mProperty;
  PRIntervalTime mStarted;
};

bool
XSelectionReader::Wait(int aType, Atom aAtom, XEvent& aEvent)
{
  SelectionEvent match = { mWindow, aAtom, aType };
  XFlush(fl_display);
  while (true) {
    if (XCheckIfEvent(fl_display, &aEvent, MatchesSelectionEvent,
                      reinterpret_cast<XPointer>(&match)))
      return true;
    PRIntervalTime elapsed = PR_IntervalNow() - mStarted;
    if (elapsed >= kSelectionTimeout)
      return false;

    struct pollfd fd = { ConnectionNumber(fl_display), POLLIN, 0 };
    int result = poll(&fd, 1, PR_IntervalToMilliseconds(kSelectionTimeout - elapsed) + 1);
    if (result == 0 || (result < 0 && errno != EINTR) ||
        (fd.revents & (POLLERR | POLLHUP | POLLNVAL)))
      return false;
  }
}

bool
XSelectionReader::Convert(Atom aTarget)
{
  XConvertSelection(fl_display, mSelection, aTarget, mProperty, mWindow, CurrentTime);
  XEvent event;
  return Wait(SelectionNotify, mSelection, event) &&
         event.xselection.target == aTarget && event.xselection.property == mProperty;
}

bool
XSelectionReader::ReadProperty(Atom& aType, int& aFormat, unsigned long& aCount,
                               unsigned char*& aData)
{
  unsigned long remaining;
  int result = XGetWindowProperty(fl_display, mWindow, mProperty, 0,
                                  kMaxSelectionBytes / 4, True, AnyPropertyType,
                                  &aType, &aFormat, &aCount, &remaining, &aData);
  return result == Success && remaining == 0 && aData;
}

bool
XSelectionReader::ContainsText(Atom aUTF8)
{
  if (!Convert(XInternAtom(fl_display, "TARGETS", False)))
    return false;
  Atom type;
  int format;
  unsigned long count;
  unsigned char* data = 0;
  bool found = false;
  if (ReadProperty(type, format, count, data) && type == XA_ATOM && format == 32) {
    const Atom* targets = reinterpret_cast<const Atom*>(data);
    for (unsigned long i = 0; i < count && !found; ++i)
      found = targets[i] == aUTF8 || targets[i] == XA_STRING;
  }
  if (data)
    XFree(data);
  return found;
}

bool
XSelectionReader::ReadText(Atom aTarget, nsCString& aText)
{
  if (!Convert(aTarget))
    return false;

  // The first PropertyNotify is for the initial reply. Discard it before
  // deleting the property to acknowledge an incremental transfer.
  SelectionEvent match = { mWindow, mProperty, PropertyNotify };
  XEvent event;
  XCheckIfEvent(fl_display, &event, MatchesSelectionEvent,
                reinterpret_cast<XPointer>(&match));
  const Atom incr = XInternAtom(fl_display, "INCR", False);
  aText.Truncate();
  bool incremental = false;
  while (true) {
    Atom type;
    int format;
    unsigned long count;
    unsigned char* data = 0;
    bool read = ReadProperty(type, format, count, data);
    bool header = read && !incremental && type == incr && format == 32 && count == 1;
    bool text = read && type == aTarget && format == 8 &&
                count <= kMaxSelectionBytes - aText.Length();
    if (text)
      aText.Append(reinterpret_cast<const char*>(data), static_cast<PRUint32>(count));
    if (data)
      XFree(data);
    if (text && (!incremental || count == 0))
      return true;
    if ((!header && !text) || !Wait(PropertyNotify, mProperty, event))
      return false;
    incremental = true;
  }
}

bool
WantsUnicode(nsISupportsArray* aFlavors)
{
  if (!aFlavors)
    return false;
  PRUint32 count = 0;
  aFlavors->Count(&count);
  for (PRUint32 i = 0; i < count; ++i) {
    nsCOMPtr<nsISupports> item = dont_AddRef(aFlavors->ElementAt(i));
    nsCOMPtr<nsISupportsCString> flavor = do_QueryInterface(item);
    nsCAutoString name;
    if (flavor && NS_SUCCEEDED(flavor->GetData(name)) && name.EqualsLiteral(kUnicodeMime))
      return true;
  }
  return false;
}

class nsFltkClipboard : public nsIClipboard
{
public:
  nsFltkClipboard() : mListening(false) {}
  virtual ~nsFltkClipboard()
  {
    if (mListening)
      Fl::remove_clipboard_notify(ClipboardChanged);
  }
  NS_DECL_ISUPPORTS
  NS_DECL_NSICLIPBOARD
  nsresult Init();

private:
  struct Clipboard
  {
    Clipboard() : nativeOwner(None) {}
    Window nativeOwner;
    nsCString utf8;
    nsCOMPtr<nsIClipboardOwner> owner;
    nsCOMPtr<nsITransferable> transferable;
  };
  Clipboard mClipboard[2];
  bool mListening;

  static void ClipboardChanged(int aIndex, void* aData);
  void CheckOwnership(int aIndex);
};

NS_IMPL_ISUPPORTS1(nsFltkClipboard, nsIClipboard)
NS_GENERIC_FACTORY_CONSTRUCTOR_INIT(nsFltkClipboard, Init)

nsresult
nsFltkClipboard::Init()
{
  nsresult rv = EnsureFltkUIThread();
  NS_ENSURE_SUCCESS(rv, rv);
  Fl::add_clipboard_notify(ClipboardChanged, this);
  mListening = true;
  return NS_OK;
}

void
nsFltkClipboard::ClipboardChanged(int aIndex, void* aData)
{
  nsCOMPtr<nsIClipboard> self = static_cast<nsFltkClipboard*>(aData);
  if (aIndex == 0 || aIndex == 1)
    static_cast<nsFltkClipboard*>(aData)->CheckOwnership(aIndex);
}

void
nsFltkClipboard::CheckOwnership(int aIndex)
{
  Clipboard& state = mClipboard[aIndex];
  if (state.nativeOwner != None &&
      XGetSelectionOwner(fl_display, SelectionAtom(aIndex)) != state.nativeOwner) {
    state.nativeOwner = None;
    state.utf8.Truncate();
    EmptyClipboard(aIndex);
  }
}

NS_IMETHODIMP
nsFltkClipboard::SetData(nsITransferable* aTransferable, nsIClipboardOwner* aOwner,
                        PRInt32 aIndex)
{
  NS_ENSURE_ARG_POINTER(aTransferable);
  NS_ENSURE_ARG(aIndex == 0 || aIndex == 1);
  nsresult rv = EnsureFltkUIThread();
  NS_ENSURE_SUCCESS(rv, rv);

  nsCOMPtr<nsISupports> data;
  PRUint32 length;
  rv = aTransferable->GetTransferData(kUnicodeMime, getter_AddRefs(data), &length);
  NS_ENSURE_SUCCESS(rv, rv);
  nsCOMPtr<nsISupportsString> string = do_QueryInterface(data, &rv);
  NS_ENSURE_SUCCESS(rv, rv);
  nsAutoString text;
  rv = string->GetData(text);
  NS_ENSURE_SUCCESS(rv, rv);
  NS_ConvertUTF16toUTF8 utf8(text);
  NS_ENSURE_TRUE(utf8.Length() <= kMaxSelectionBytes, NS_ERROR_FAILURE);

  Clipboard& state = mClipboard[aIndex];
  nsCOMPtr<nsIClipboardOwner> previousOwner = state.owner;
  nsCOMPtr<nsITransferable> previousData = state.transferable;
  Fl::copy(utf8.get(), utf8.Length(), aIndex);
  state.nativeOwner = XGetSelectionOwner(fl_display, SelectionAtom(aIndex));
  state.utf8 = utf8;
  state.owner = aOwner;
  state.transferable = aTransferable;
  if (previousOwner && (previousOwner != aOwner || previousData != aTransferable))
    previousOwner->LosingOwnership(previousData);
  return NS_OK;
}

NS_IMETHODIMP
nsFltkClipboard::GetData(nsITransferable* aTransferable, PRInt32 aIndex)
{
  NS_ENSURE_ARG_POINTER(aTransferable);
  NS_ENSURE_ARG(aIndex == 0 || aIndex == 1);
  nsresult rv = EnsureFltkUIThread();
  NS_ENSURE_SUCCESS(rv, rv);
  nsCOMPtr<nsISupportsArray> flavors;
  rv = aTransferable->FlavorsTransferableCanImport(getter_AddRefs(flavors));
  NS_ENSURE_SUCCESS(rv, rv);
  if (!WantsUnicode(flavors))
    return NS_OK;

  CheckOwnership(aIndex);
  Atom selection = SelectionAtom(aIndex);
  Atom utf8 = XInternAtom(fl_display, "UTF8_STRING", False);
  nsAutoString text;
  if (mClipboard[aIndex].nativeOwner != None) {
    CopyUTF8toUTF16(mClipboard[aIndex].utf8, text);
  } else {
    if (XGetSelectionOwner(fl_display, selection) == None)
      return NS_OK;
    nsCString bytes;
    XSelectionReader request(selection);
    if (request.ReadText(utf8, bytes)) {
      CopyUTF8toUTF16(bytes, text);
    } else {
      // Use a separate request window so late UTF-8 replies cannot collide.
      XSelectionReader latin1(selection);
      if (!latin1.ReadText(XA_STRING, bytes))
        return NS_OK;
      CopyASCIItoUTF16(bytes, text);
    }
  }

  nsCOMPtr<nsISupportsString> value = do_CreateInstance("@mozilla.org/supports-string;1", &rv);
  NS_ENSURE_SUCCESS(rv, rv);
  rv = value->SetData(text);
  NS_ENSURE_SUCCESS(rv, rv);
  return aTransferable->SetTransferData(kUnicodeMime, value, text.Length() * sizeof(PRUnichar));
}

NS_IMETHODIMP
nsFltkClipboard::EmptyClipboard(PRInt32 aIndex)
{
  NS_ENSURE_ARG(aIndex == 0 || aIndex == 1);
  nsresult rv = EnsureFltkUIThread();
  NS_ENSURE_SUCCESS(rv, rv);
  Clipboard& state = mClipboard[aIndex];
  nsCOMPtr<nsIClipboardOwner> owner;
  nsCOMPtr<nsITransferable> data;
  owner.swap(state.owner);
  data.swap(state.transferable);
  if (owner)
    owner->LosingOwnership(data);
  return NS_OK;
}

NS_IMETHODIMP
nsFltkClipboard::HasDataMatchingFlavors(nsISupportsArray* aFlavors,
                                        PRInt32 aIndex, PRBool* aMatches)
{
  NS_ENSURE_ARG_POINTER(aMatches);
  *aMatches = PR_FALSE;
  NS_ENSURE_ARG(aIndex == 0 || aIndex == 1);
  nsresult rv = EnsureFltkUIThread();
  NS_ENSURE_SUCCESS(rv, rv);
  if (!WantsUnicode(aFlavors))
    return NS_OK;

  CheckOwnership(aIndex);
  Atom selection = SelectionAtom(aIndex);
  if (mClipboard[aIndex].nativeOwner != None)
    *aMatches = PR_TRUE;
  else if (XGetSelectionOwner(fl_display, selection) != None) {
    XSelectionReader request(selection);
    *aMatches = request.ContainsText(XInternAtom(fl_display, "UTF8_STRING", False));
  }
  return NS_OK;
}

NS_IMETHODIMP
nsFltkClipboard::SupportsSelectionClipboard(PRBool* aSupported)
{
  NS_ENSURE_ARG_POINTER(aSupported);
  *aSupported = PR_TRUE;
  return NS_OK;
}

} // namespace

NS_IMETHODIMP
CreateFltkClipboard(nsISupports* aOuter, REFNSIID aIID, void** aResult)
{
  return nsFltkClipboardConstructor(aOuter, aIID, aResult);
}
