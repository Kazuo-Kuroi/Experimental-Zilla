/* SPDX-License-Identifier: MPL-1.1 */
#ifndef nsIXlibAppShell_h__
#define nsIXlibAppShell_h__

#include "nsISupports.h"

#define NS_IXLIBAPPSHELL_IID \
  {0x5ba55ab7, 0xaa70, 0x474d, \
    {0x8f, 0xb2, 0xb8, 0x0a, 0x29, 0xba, 0x71, 0xc8}}

class nsIXlibAppShell : public nsISupports
{
public:
  NS_DEFINE_STATIC_IID_ACCESSOR(NS_IXLIBAPPSHELL_IID)

  // Dispatch a bounded batch on the UI thread after nsIAppShell::Spinup.
  NS_IMETHOD PumpEvents() = 0;
};

#endif
