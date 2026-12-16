#pragma once
#include "base/fn.h"
#include "base/str.h"

namespace iw::platform {

struct DBusError {
  const char* name;
  const char* message;
  unsigned int dummy;
  void* padding;
};
struct DBusConnection;
struct DBusMessage;
// DBusMessageIter is a public struct of 72 bytes on 64-bit systems: room to spare.
struct DBusMessageIter {
  alignas(8) unsigned char opaque[128];
};

struct DBusApi {
  void (*error_init)(DBusError*);
  void (*error_free)(DBusError*);
  DBusConnection* (*bus_get)(int, DBusError*);
  DBusConnection* (*bus_get_private)(int, DBusError*);
  const char* (*bus_get_unique_name)(DBusConnection*);
  void (*bus_add_match)(DBusConnection*, const char*, DBusError*);
  void (*bus_remove_match)(DBusConnection*, const char*, DBusError*);
  void (*set_exit_on_disconnect)(DBusConnection*, u32);
  u32 (*get_is_connected)(DBusConnection*);
  void (*connection_close)(DBusConnection*);
  void (*connection_unref)(DBusConnection*);
  u32 (*send)(DBusConnection*, DBusMessage*, u32*);
  void (*flush)(DBusConnection*);
  u32 (*read_write)(DBusConnection*, int);
  u32 (*has_messages_to_send)(DBusConnection*);
  DBusMessage* (*pop_message)(DBusConnection*);
  int (*get_dispatch_status)(DBusConnection*);
  u32 (*get_unix_fd)(DBusConnection*, int*);
  DBusMessage* (*new_method_call)(const char*, const char*, const char*, const char*);
  void (*unref)(DBusMessage*);
  int (*get_type)(DBusMessage*);
  const char* (*get_sender)(DBusMessage*);
  u32 (*get_reply_serial)(DBusMessage*);
  u32 (*is_signal)(DBusMessage*, const char*, const char*);
  const char* (*get_path)(DBusMessage*);
  const char* (*get_error_name)(DBusMessage*);
  u32 (*iter_init)(DBusMessage*, DBusMessageIter*);
  void (*iter_init_append)(DBusMessage*, DBusMessageIter*);
  u32 (*iter_append_basic)(DBusMessageIter*, int, const void*);
  u32 (*iter_open_container)(DBusMessageIter*, int, const char*, DBusMessageIter*);
  u32 (*iter_close_container)(DBusMessageIter*, DBusMessageIter*);
  void (*iter_abandon_container)(DBusMessageIter*, DBusMessageIter*);
  int (*iter_get_arg_type)(DBusMessageIter*);
  void (*iter_get_basic)(DBusMessageIter*, void*);
  void (*iter_recurse)(DBusMessageIter*, DBusMessageIter*);
  u32 (*iter_next)(DBusMessageIter*);
  DBusConnection* (*open_private)(const char*, DBusError*);
  u32 (*bus_register)(DBusConnection*, DBusError*);
  DBusMessage* (*new_method_return)(DBusMessage*);
  DBusMessage* (*new_error)(DBusMessage*, const char*, const char*);
  DBusMessage* (*new_signal)(const char*, const char*, const char*);
  const char* (*get_interface)(DBusMessage*);
  const char* (*get_member)(DBusMessage*);
  const char* (*get_signature)(DBusMessage*);
  DBusConnection* conn;
  int fd;
  u32 owner_lookup = 0;  // theme connection only: outstanding initial GetNameOwner
  u8 signalled_fields = 0;  // live fields received since the pending ReadAll was sent
};

enum : int {
  kDBusString = 's',
  kDBusBool = 'b',
  kDBusUint32 = 'u',
  kDBusDouble = 'd',
  kDBusByte = 'y',
  kDBusObjectPath = 'o',
  kDBusArray = 'a',
  kDBusVariant = 'v',
  kDBusStruct = 'r',
  kDBusDictEntry = 'e',
  kDBusMethodReturn = 2,
  kDBusErrorReply = 3,
  kDBusSignal = 4,
};

// Private X11 integration. The accessibility connection never shares the theme/dialog bus.
struct AccessBus {
  DBusApi* api;
  DBusConnection* conn;
  int fd;
  void (*message)(DBusMessage*);
  void (*lost)();
};
// Completion is delivered by the UI loop, never from the handshake worker. Closing cancels
// delivery even if authentication or Hello is still waiting on the other end.
bool x11_access_connect(const char* address, void (*ready)(AccessBus*), void (*message)(DBusMessage*), void (*lost)());
void x11_access_disconnect();
struct Window;
struct App;
// A window calls its owner's listener synchronously; removing it stops all notifications.
using AccessTitleChanged = void (*)(App*, Str);
void x11_access_watch_title(Window* window, AccessTitleChanged changed);
}  // namespace iw::platform
