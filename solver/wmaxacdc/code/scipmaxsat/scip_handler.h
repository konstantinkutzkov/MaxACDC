#ifndef SCIP_HANDLER_H
#define SCIP_HANDLER_H

#include <objscip/objscip.h>
#include <scip/scip.h>

#include <chrono>
#include <cmath>
#include <iostream>

namespace Minisat {
class GapMonitorEventhdlr : public scip::ObjEventhdlr {
 public:
  double lastGap;
  double gapThreshold;
  int stagnationEventLimit;
  int lpSolvedSinceLastGap;
  int verbosityLevel;
  SCIP* scip;

  GapMonitorEventhdlr(SCIP* scip, int stagnationLimit, double threshold = 1e-4,
                      int verb = 1)
      : ObjEventhdlr(scip, "GapMonitor", "Stops solving if gap stagnates"),
        lastGap(SCIP_INVALID),
        gapThreshold(threshold),
        stagnationEventLimit(stagnationLimit),
        lpSolvedSinceLastGap(0),
        verbosityLevel(verb),
        scip(scip) {}

  // Called when the event is triggered
  SCIP_RETCODE scip_exec(SCIP* scip, SCIP_EVENTHDLR* eventhdlr,
                         SCIP_EVENT* event,
                         SCIP_EVENTDATA* eventdata) override {
    double currentGap = SCIPgetGap(scip);

    if (verbosityLevel >= 2) {
      auto now = std::chrono::steady_clock::now();
      std::cout << "c GapMonitorEventhdlr: cur_time(s)="
                << std::chrono::duration_cast<std::chrono::seconds>(
                       now.time_since_epoch())
                       .count()
                << " gap=" << currentGap
                << " lpSolvedEventCount=" << lpSolvedSinceLastGap << std::endl;
    }

    if (!SCIPisInfinity(scip, currentGap) &&
        (lastGap < 0 || std::fabs(currentGap - lastGap) > gapThreshold)) {
      // Gap improved significantly
      lastGap = currentGap;
      lpSolvedSinceLastGap = 0;
    } else {
      // No significant gap improvement -> count up.
      lpSolvedSinceLastGap++;
      if (lpSolvedSinceLastGap >= stagnationEventLimit) {
        if (verbosityLevel >= 1) {
          std::cout << "c Gap hasn't changed for " << stagnationEventLimit
                    << " events. Stopping...\n";
        }
        SCIP_CALL(SCIPinterruptSolve(scip));  // This stops solving!
      }
    }

    return SCIP_OKAY;
  }

  // Register to the event
  SCIP_RETCODE scip_init(SCIP* scip, SCIP_EVENTHDLR* eventhdlr) override {
    assert(eventhdlr != nullptr);  // Make sure it's found
    SCIP_CALL(SCIPcatchEvent(
        scip, SCIP_EVENTTYPE_LPSOLVED | SCIP_EVENTTYPE_BESTSOLFOUND, eventhdlr,
        nullptr, nullptr));
    return SCIP_OKAY;
  }

  // Unregister
  SCIP_RETCODE scip_exit(SCIP* scip, SCIP_EVENTHDLR* eventhdlr) override {
    assert(eventhdlr != nullptr);  // Make sure it's found
    SCIP_CALL(SCIPdropEvent(
        scip, SCIP_EVENTTYPE_LPSOLVED | SCIP_EVENTTYPE_BESTSOLFOUND, eventhdlr,
        nullptr, -1));
    return SCIP_OKAY;
  }
};

}  // namespace Minisat

#endif  // SCIP_MAXSAT_H
