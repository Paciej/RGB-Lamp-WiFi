#ifndef TOPICS_H
#define TOPICS_H

namespace Topic {
  // statuses
  constexpr const char* Power       = "power";
  constexpr const char* Color       = "color";
  constexpr const char* Brightness  = "brightness";
  constexpr const char* Mode        = "mode";
  constexpr const char* Temp        = "temperature";
  // messages
  constexpr const char* TempMsg     = "temperature/message";
  constexpr const char* ModeMsg     = "mode/message";
}

#endif