/* SPDX-License-Identifier: MPL-1.1 */
#include "BrowserWindow.h"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Input.H>
#include <FL/fl_ask.H>
#include <string>

BrowserWindow::BrowserWindow()
  : Fl_Double_Window(960, 680, "RetroZilla FLTK"), backend_(0)
{
  Fl_Group* toolbar = new Fl_Group(0, 0, w(), 42);
  back_ = new Fl_Button(8, 7, 56, 28, "Back");
  forward_ = new Fl_Button(68, 7, 66, 28, "Forward");
  reload_ = new Fl_Button(138, 7, 64, 28, "Reload");
  stop_ = new Fl_Button(206, 7, 48, 28, "Stop");
  address_ = new Fl_Input(262, 7, w() - 322, 28);
  address_->tooltip("Address");
  address_->when(FL_WHEN_ENTER_KEY_ALWAYS);
  Fl_Button* go = new Fl_Button(w() - 56, 7, 48, 28, "Go");
  toolbar->end();
  toolbar->resizable(address_);

  content_ = new Fl_Window(0, 42, w(), h() - 42);
  content_->color(FL_WHITE);
  content_->end();
  end();
  resizable(content_);
  size_range(460, 240);

  back_->callback(Navigate, this);
  forward_->callback(Navigate, this);
  reload_->callback(Navigate, this);
  stop_->callback(Navigate, this);
  address_->callback(Navigate, this);
  go->callback(Navigate, this);
  callback(Close, this);
  SetHistory(false, false);
}

BrowserWindow::~BrowserWindow()
{
  Fl::remove_timeout(Tick, this);
}

void BrowserWindow::Open()
{
  show();
  // Gecko opens a separate X connection and needs the parent XID published.
  XSync(fl_display, False);
  address_->take_focus();
}

void BrowserWindow::Run()
{
  while (backend_ && shown())
    Fl::wait(0.05);
}

void BrowserWindow::RequestClose()
{
  // Keep the X parent alive until Gecko has destroyed its children.
  Connect(0);
}

Window BrowserWindow::ContentWindow() const
{
  return fl_xid(content_);
}

int BrowserWindow::ContentWidth() const { return content_->w(); }
int BrowserWindow::ContentHeight() const { return content_->h(); }

void BrowserWindow::Connect(BrowserBackend* backend)
{
  Fl::remove_timeout(Tick, this);
  backend_ = backend;
  if (backend_)
    Fl::add_timeout(0.01, Tick, this);
}

void BrowserWindow::Tick(void* data)
{
  BrowserWindow* window = static_cast<BrowserWindow*>(data);
  window->backend_->Pump();
  if (window->backend_ && window->shown())
    Fl::repeat_timeout(0.01, Tick, window);
}

bool BrowserWindow::Load(const char* url)
{
  return backend_ && *url && backend_->Load(url);
}

void BrowserWindow::SetLocation(const char* url)
{
  address_->value(url);
}

void BrowserWindow::SetTitle(const char* title)
{
  std::string caption = *title ? std::string(title) + " - " : "";
  caption += "RetroZilla FLTK";
  copy_label(caption.c_str());
}

void BrowserWindow::SetHistory(bool back, bool forward)
{
  if (back) back_->activate();
  else back_->deactivate();

  if (forward) forward_->activate();
  else forward_->deactivate();
}

void BrowserWindow::resize(int x, int y, int width, int height)
{
  Fl_Double_Window::resize(x, y, width, height);
  if (backend_)
    backend_->Resize(ContentWidth(), ContentHeight());
}

int BrowserWindow::handle(int event)
{
  if (event == FL_PUSH && Fl::event_y() < content_->y())
    XSetInputFocus(fl_display, fl_xid(this), RevertToParent, CurrentTime);

  return Fl_Double_Window::handle(event);
}

void BrowserWindow::Navigate(Fl_Widget* widget, void* data)
{
  BrowserWindow* window = static_cast<BrowserWindow*>(data);
  BrowserBackend* backend = window->backend_;
  if (!backend)
    return;

  if (widget == window->back_)
    backend->Back();
  else if (widget == window->forward_)
    backend->Forward();
  else if (widget == window->reload_)
    backend->Reload();
  else if (widget == window->stop_)
    backend->Stop();
  else if (*window->address_->value() && !window->Load(window->address_->value()))
    fl_alert("Could not open that address.");
}

void BrowserWindow::Close(Fl_Widget*, void* data)
{
  static_cast<BrowserWindow*>(data)->RequestClose();
}
