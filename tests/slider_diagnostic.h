#pragma once
#include "test.h"
#include <stdio.h>
#if IW_OS_WINDOWS
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace iw::ui {

// Capture the short grid diagnostic around a mount and rerender, not runner output.
template<typename Render> void check_slider_diagnostic(Render render, Str expected) {
  int fd[2];
  fflush(stderr);
#if IW_OS_WINDOWS
  REQUIRE(_pipe(fd, 4096, _O_BINARY) == 0);
  int err = _fileno(stderr), saved = _dup(err);
  REQUIRE(saved >= 0 && _dup2(fd[1], err) == 0);
  _close(fd[1]);
#else
  REQUIRE(pipe(fd) == 0);
  int err = fileno(stderr), saved = dup(err);
  REQUIRE(saved >= 0 && dup2(fd[1], err) >= 0);
  close(fd[1]);
#endif
  render();
  fflush(stderr);
  char buf[1024]{};
#if IW_OS_WINDOWS
  REQUIRE(_dup2(saved, err) == 0);
  _close(saved);
  int bytes = _read(fd[0], buf, sizeof(buf));
  _close(fd[0]);
#else
  REQUIRE(dup2(saved, err) >= 0);
  close(saved);
  auto bytes = read(fd[0], buf, sizeof(buf));
  close(fd[0]);
#endif
  REQUIRE(bytes >= 0);
  if (bytes && buf[bytes - 1] == '\n') --bytes;
  if (bytes && buf[bytes - 1] == '\r') --bytes;
  EXPECT_EQ(Str(buf, (usize)bytes), IW_DEBUG ? expected : Str{});
}

}  // namespace iw::ui
