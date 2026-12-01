/* SPDX-License-Identifier: MPL-1.1 */
#ifndef RetroZillaBrowserWindow_h
#define RetroZillaBrowserWindow_h

#include <FL/Fl_Double_Window.H>
#include <FL/x.H>

class Fl_Button;
class Fl_Input;
class Fl_Window;

class BrowserBackend {
public:
  virtual ~BrowserBackend() {}
  virtual bool Load(const char* url) = 0;
  virtual void Back() = 0;
  virtual void Forward() = 0;
  virtual void Reload() = 0;
  virtual void Stop() = 0;
  virtual void Resize(int width, int height) = 0;
  virtual void Pump() = 0;
};

class BrowserWindow : public Fl_Double_Window {
public:
  BrowserWindow();
  ~BrowserWindow();
  void Open();
  void Run();
  void RequestClose();
  Window ContentWindow() const;
  int ContentWidth() const;
  int ContentHeight() const;
  void Connect(BrowserBackend* backend);
  bool Load(const char* url);
  void SetLocation(const char* url);
  void SetTitle(const char* title);
  void SetHistory(bool back, bool forward);

  virtual void resize(int x, int y, int w, int h);
  virtual int handle(int event);

private:
  static void Navigate(Fl_Widget* widget, void* data);
  static void Tick(void* data);
  static void Close(Fl_Widget* widget, void* data);

  BrowserBackend* backend_;
  Fl_Button* back_;
  Fl_Button* forward_;
  Fl_Button* reload_;
  Fl_Button* stop_;
  Fl_Input* address_;
  Fl_Window* content_;
};

#endif
