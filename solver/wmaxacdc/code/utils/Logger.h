#ifndef SCIP_MAXSAT_UTILS_LOGGER_H
#define SCIP_MAXSAT_UTILS_LOGGER_H

#include <iostream>
#include <ostream>

#include "core/PrintFlags.h"

namespace Minisat {

class Log {
 public:
  using Manipulator = std::ostream& (*)(std::ostream&);

  enum Level {
    Silent,
    Some,  // the default state if not specified.
    More,

    Fatal = Silent,
    Error = Silent,
    Warning = Some,
    Info = Some,
    Debug = More
  };

#ifdef TURN_OFF_LOG
  static bool isTurnedOn(int level) { return false; }
  static bool isTurnedOff(int level) { return true; }
#else
  bool isTurnedOn(int level) { return (level <= max_level); }
  bool isTurnedOff(int level) { return !isTurnedOn(level); }
#endif  // SCIP_MAXSAT_DEBUG

  Log(int maxLevel, int logLevel, std::ostream& logFile)
      : max_level(maxLevel), level(logLevel), os(logFile) {}
  Log(int maxLevel, int logLevel) : Log(maxLevel, logLevel, std::cout) {}

  template <typename T>
  Log& operator<<(const T& obj) {
    if (isTurnedOn(level)) {
      os << obj;
    }
    return *this;
  }
  Log& operator<<(Manipulator manip) {
    if (isTurnedOn(level)) {
      os << manip;
    }
    return *this;
  }

 protected:
  int max_level;
  int level;
  std::ostream& os;
};

}  // namespace Minisat

#endif  // SCIP_MAXSAT_UTILS_LOGGER_H
