/* SPDX-License-Identifier: MPL-1.1 */

#include "nsCOMPtr.h"
#include "nsIAppShell.h"
#include "nsIEventQueue.h"
#include "nsIEventQueueService.h"
#include "nsIGenericFactory.h"
#include "nsServiceManagerUtils.h"

#include <FL/Fl.H>
#include <FL/x.H>
#include <list>

nsresult EnsureFltkUIThread();

namespace {

struct QueueWatch {
  QueueWatch(nsIEventQueue* aQueue, int aFd)
    : queue(aQueue), fd(aFd), listeners(0) {}
  nsCOMPtr<nsIEventQueue> queue;
  int fd;
  unsigned listeners;
};

typedef std::list<QueueWatch*> QueueWatches;
// FLTK accepts just one read callback per descriptor across all shell instances.
QueueWatches sWatches;
PRThread* sUIThread = nsnull;
const double kWaitForEvent = 1e20;

void DispatchQueue(int, void* aData)
{
  nsCOMPtr<nsIEventQueue> queue = static_cast<QueueWatch*>(aData)->queue;
  // An event can remove the watch or enter another FLTK event loop.
  queue->ProcessPendingEvents();
}

class nsFltkAppShell : public nsIAppShell
{
public:
  nsFltkAppShell() : mRunning(PR_FALSE), mExitRequested(PR_FALSE) {}
  virtual ~nsFltkAppShell() { Spindown(); }

  NS_DECL_ISUPPORTS
  NS_DECL_NSIAPPSHELL

private:
  void RemoveWatch(QueueWatches::iterator aWatch);
  nsCOMPtr<nsIEventQueue> mThreadQueue;
  QueueWatches mWatches;
  PRBool mRunning;
  PRBool mExitRequested;
};

NS_IMPL_ISUPPORTS1(nsFltkAppShell, nsIAppShell)
NS_GENERIC_FACTORY_CONSTRUCTOR(nsFltkAppShell)

NS_IMETHODIMP
nsFltkAppShell::Create(int*, char**)
{
  return EnsureFltkUIThread();
}

NS_IMETHODIMP
nsFltkAppShell::Spinup()
{
  nsresult rv = Create(nsnull, nsnull);
  NS_ENSURE_SUCCESS(rv, rv);
  if (mThreadQueue)
    return NS_OK;

  nsCOMPtr<nsIEventQueueService> service =
    do_GetService(NS_EVENTQUEUESERVICE_CONTRACTID, &rv);
  NS_ENSURE_SUCCESS(rv, rv);

  nsCOMPtr<nsIEventQueue> queue;
  service->GetThreadEventQueue(NS_CURRENT_THREAD, getter_AddRefs(queue));
  if (!queue) {
    rv = service->CreateThreadEventQueue();
    NS_ENSURE_SUCCESS(rv, rv);
    rv = service->GetThreadEventQueue(NS_CURRENT_THREAD, getter_AddRefs(queue));
    NS_ENSURE_SUCCESS(rv, rv);
  }
  rv = ListenToEventQueue(queue, PR_TRUE);
  NS_ENSURE_SUCCESS(rv, rv);
  mThreadQueue = queue;
  return NS_OK;
}

NS_IMETHODIMP
nsFltkAppShell::ListenToEventQueue(nsIEventQueue* aQueue, PRBool aListen)
{
  NS_ENSURE_ARG_POINTER(aQueue);

  if (!aListen) {
    NS_ENSURE_STATE(!sUIThread || sUIThread == PR_GetCurrentThread());
    for (QueueWatches::iterator i = mWatches.begin(); i != mWatches.end(); ++i) {
      if ((*i)->queue == aQueue) {
        RemoveWatch(i);
        break;
      }
    }
    return NS_OK;
  }

  nsresult rv = Create(nsnull, nsnull);
  NS_ENSURE_SUCCESS(rv, rv);

  PRBool onCurrentThread = PR_FALSE;
  rv = aQueue->IsOnCurrentThread(&onCurrentThread);
  NS_ENSURE_SUCCESS(rv, rv);
  NS_ENSURE_TRUE(onCurrentThread, NS_ERROR_INVALID_ARG);
  int fd = aQueue->GetEventQueueSelectFD();
  NS_ENSURE_TRUE(fd >= 0, NS_ERROR_NOT_AVAILABLE);

  for (QueueWatches::iterator i = sWatches.begin(); i != sWatches.end(); ++i) {
    QueueWatch* watch = *i;
    if (watch->fd == fd) {
      NS_ENSURE_TRUE(watch->queue == aQueue, NS_ERROR_UNEXPECTED);
      mWatches.push_back(watch);
      ++watch->listeners;
      return NS_OK;
    }
  }

  QueueWatch* watch = new QueueWatch(aQueue, fd);
  NS_ENSURE_TRUE(watch, NS_ERROR_OUT_OF_MEMORY);
  mWatches.push_back(watch);
  sWatches.push_back(watch);
  watch->listeners = 1;
  Fl::add_fd(fd, FL_READ, DispatchQueue, watch);
  return NS_OK;
}

void
nsFltkAppShell::RemoveWatch(QueueWatches::iterator aWatch)
{
  QueueWatch* watch = *aWatch;
  mWatches.erase(aWatch);
  if (--watch->listeners == 0) {
    Fl::remove_fd(watch->fd, FL_READ);
    sWatches.remove(watch);
    delete watch;
  }
}

NS_IMETHODIMP
nsFltkAppShell::Spindown()
{
  while (!mWatches.empty())
    RemoveWatch(mWatches.begin());
  mThreadQueue = nsnull;
  return NS_OK;
}

NS_IMETHODIMP
nsFltkAppShell::Run()
{
  NS_ENSURE_STATE(!mRunning);
  nsresult rv = Spinup();
  NS_ENSURE_SUCCESS(rv, rv);

  mRunning = PR_TRUE;
  while (!mExitRequested)
    Fl::wait(kWaitForEvent);
  mRunning = PR_FALSE;
  mExitRequested = PR_FALSE;
  Fl::do_widget_deletion();
  return Spindown();
}

NS_IMETHODIMP
nsFltkAppShell::GetNativeEvent(PRBool& aRealEvent, void*& aEvent)
{
  // FLTK owns native event dispatch. Gecko's nested loops request one FLTK
  // iteration through DispatchNativeEvent, as they do with the GTK2 shell.
  aRealEvent = PR_FALSE;
  aEvent = nsnull;
  return mExitRequested ? NS_ERROR_ABORT : NS_OK;
}

NS_IMETHODIMP
nsFltkAppShell::DispatchNativeEvent(PRBool, void*)
{
  NS_ENSURE_STATE(mThreadQueue);
  if (mExitRequested)
    return NS_ERROR_ABORT;
  // A timeout can complete a modal loop before FLTK begins its next
  // wait. Bound this iteration so the Gecko caller can recheck its state.
  Fl::wait(0.05);
  return NS_OK;
}

NS_IMETHODIMP
nsFltkAppShell::Exit()
{
  NS_ENSURE_STATE(!sUIThread || sUIThread == PR_GetCurrentThread());
  mExitRequested = PR_TRUE;
  if (sUIThread)
    Fl::awake();
  return NS_OK;
}

} // namespace

nsresult
EnsureFltkUIThread()
{
  if (sUIThread)
    return sUIThread == PR_GetCurrentThread() ? NS_OK : NS_ERROR_FAILURE;

  if (!fl_display) {
    Display* display = XOpenDisplay(0);
    NS_ENSURE_TRUE(display, NS_ERROR_NOT_AVAILABLE);
    fl_open_display(display);
  }
  // Enable FLTK's wakeup pipe so Exit can interrupt a pending wait.
  NS_ENSURE_TRUE(Fl::lock() == 0, NS_ERROR_NOT_AVAILABLE);
  sUIThread = PR_GetCurrentThread();
  return NS_OK;
}

NS_IMETHODIMP
CreateFltkAppShell(nsISupports* aOuter, REFNSIID aIID, void** aResult)
{
  return nsFltkAppShellConstructor(aOuter, aIID, aResult);
}
