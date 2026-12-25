/**
 * @file src/home_surface.h
 * @brief The window that shows Home on the streamed desktop.
 */
#pragma once

#include <string>

namespace home::surface {
  // Whether this host has a browser that can show Home full screen.
  bool available();
  // Open Home, or bring it in front of a running game. Returns immediately.
  void show();
  // Step aside for a game without losing the user's place.
  void hide();
  // Close the window and sign it out. Called when the session ends.
  void close();
}  // namespace home::surface
