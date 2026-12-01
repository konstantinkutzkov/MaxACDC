// MaxACDC: preprocessing step telemetry (`c prep {...}` when the search starts,
// and `-acdc-prep-only`). Each step records a snapshot before and after it:
// CPU time, MaxCDCL's work counters, and formula counts. Snapshot CPU time is
// subtracted from the steps and reported separately as `overhead`. Read-only:
// search behavior is untouched.

#include <cinttypes>
#include <cstdio>
#include <string>

#include "core/Solver.h"
#include "utils/System.h"

using namespace Minisat;

Solver::PrepSnap Solver::prepSnap() {
  PrepSnap s;
  for (int i = 0; i < clauses.size(); i++) {
    const CRef cr = clauses[i];
    if (removed(cr)) continue;
    const Clause& c = ca[cr];
    if (c.learnt()) continue;
    s.clauses++;
    s.lits += (uint64_t)c.size();
  }
  s.ticks = ticks;
  s.sTicks = s_ticks;
  s.lkTicks = lk_ticks;
  s.props = propagations;
  s.sProps = s_propagations;
  s.vars = nVars();
  s.fixed = trail.size();
  s.elim = eliminatedVars.size();
  s.soft = prepSoftMade ? allSoftLits.size() : softClauses.size();
  s.derived = prepSoftMade ? derivedCost : 0;  // set by MaxCDCL only once the soft literals exist
  s.equiv = equivLits.size();
  return s;
}

void Solver::prepBegin(const char* name) {
  const double t0 = cpuTime();
  PrepStep st;
  st.name = name;
  st.a = prepSnap();
  st.a.cpu = cpuTime();  // the step starts after the counting
  prepOverhead += st.a.cpu - t0;
  prepSteps.push_back(st);
}

void Solver::prepEnd() {
  if (prepSteps.empty()) return;
  const double t1 = cpuTime();  // the step ends before the counting
  PrepSnap s = prepSnap();
  s.cpu = t1;
  prepOverhead += cpuTime() - t1;
  prepSteps.back().b = s;
}

void Solver::prepPrint() {
  std::string out = "c prep {\"steps\": [";
  char buf[1024];
  for (size_t k = 0; k < prepSteps.size(); k++) {
    const PrepStep& st = prepSteps[k];
    const PrepSnap &a = st.a, &b = st.b;
    snprintf(buf, sizeof buf,
             "%s{\"step\": \"%s\", \"cpu\": %.3f, \"ticks\": %" PRIu64 ", \"s_ticks\": %" PRIu64 ", \"lk_ticks\": %" PRIu64
             ", \"props\": %" PRIu64 ", \"s_props\": %" PRIu64 ", \"clauses\": [%" PRId64 ", %" PRId64 "], \"lits\": [%" PRIu64
             ", %" PRIu64 "], \"vars\": [%" PRId64 ", %" PRId64 "], \"fixed\": [%" PRId64 ", %" PRId64 "], \"elim\": [%" PRId64
             ", %" PRId64 "], \"soft\": [%" PRId64 ", %" PRId64 "], \"derived\": [%" PRId64 ", %" PRId64 "], \"equiv\": [%" PRId64
             ", %" PRId64 "]}",
             k ? ", " : "", st.name.c_str(), b.cpu - a.cpu, b.ticks - a.ticks, b.sTicks - a.sTicks, b.lkTicks - a.lkTicks,
             b.props - a.props, b.sProps - a.sProps, a.clauses, b.clauses, a.lits, b.lits, a.vars, b.vars, a.fixed, b.fixed,
             a.elim, b.elim, a.soft, b.soft, a.derived, b.derived, a.equiv, b.equiv);
    out += buf;
  }
  snprintf(buf, sizeof buf, "], \"overhead\": %.3f, \"total\": %.3f}", prepOverhead, cpuTime());
  out += buf;
  printf("%s\n", out.c_str());
  fflush(stdout);
}
