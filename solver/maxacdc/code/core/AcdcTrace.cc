// MaxACDC, C13 step 7a (11 Nov): the trace of the lookahead's contradictions,
// for the necessity test (solver/PLAN.md, C13, step 7). The format is described
// in solver/maxacdc/FORK.md and read by tools/analysis/c13_trace.py.
//
// The solver only writes. The functions below read its state (the watch lists,
// the clauses, the trail, the explanations of the lookahead mode) and change
// none of it, so the search is the same with and without the trace.

#include <zlib.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/PrintFlags.h"
#include "core/Solver.h"

using namespace Minisat;

// Of the contradictions that have a group and did not use a constraint, one in
// this many is written. Fixes and units are all written.
static const uint64_t kTraceUnusedEvery = 16;

struct Solver::AcdcTraceState {
  gzFile file = nullptr;
  std::string buf;
  // The clause database as a multiset: the hash of a clause (of its set of
  // literals) -> how many clauses have it. 'prev' is the one written so far.
  std::unordered_map<uint64_t, int> prev, now;
  std::vector<int> prevN;  // the assignment of the previous call, as literal numbers
  int nvars = 0;           // the number of variables that the file has announced
  uint64_t lastClLits = 0, lastLtLits = 0;  // the sizes of the database at the last sync
  bool needSync = true;
  uint64_t callId = 0;
  uint64_t seen = 0, seenUsed = 0, unusedSeen = 0;  // contradictions of the first phase
  uint64_t logged = 0, loggedUsed = 0, loggedGroups = 0, loggedFixes = 0, loggedUnits = 0;
  uint64_t d0 = 0, added = 0, removed = 0, syncs = 0, calls = 0;
  void flush(bool force) {
    if (force || buf.size() >= (1u << 20)) {
      if (!buf.empty()) gzwrite(file, buf.data(), (unsigned)buf.size());
      buf.clear();
    }
  }
};

static inline uint64_t mix64(uint64_t x) {  // the finalizer of splitmix64
  x += 0x9e3779b97f4a7c15ULL;
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
  return x ^ (x >> 31);
}

// A hash of the set of literals of a clause: the sum of a mix of each literal
// number, so that it does not depend on their order (the watches swap them).
static uint64_t clauseHash(const Clause& c) {
  uint64_t h = mix64((uint64_t)c.size() + 0x100000000ULL);
  for (int i = 0; i < c.size(); i++) h += mix64((uint64_t)toInt(c[i]));
  return h;
}

static void putU(std::string& b, uint64_t v) {  // an unsigned integer, 7 bits at a time
  while (v >= 0x80) {
    b.push_back((char)(v | 0x80));
    v >>= 7;
  }
  b.push_back((char)v);
}

static void putHash(std::string& b, uint64_t h) {
  for (int i = 0; i < 8; i++) b.push_back((char)(h >> (8 * i)));
}

static void putClause(std::string& b, const Clause& c) {
  putU(b, (uint64_t)c.size());
  for (int i = 0; i < c.size(); i++) putU(b, (uint64_t)toInt(c[i]));
}

static void putLits(std::string& b, const vec<Lit>& ls) {
  putU(b, (uint64_t)ls.size());
  for (int i = 0; i < ls.size(); i++) putU(b, (uint64_t)toInt(ls[i]));
}

// The encodings of the bound add variables during the search; a record 'H' announces them, before any
// record that mentions them.
static void traceVars(const Solver& sv, Solver::AcdcTraceState& s) {
  if (sv.nVars() == s.nvars) return;
  s.nvars = sv.nVars();
  s.buf.push_back('H');
  putU(s.buf, (uint64_t)s.nvars);
}

void Solver::traceStart() {
  if (trs) return;
  trs = new AcdcTraceState();
  trs->file = gzopen(pcTracePath.c_str(), "wb1");
  if (!trs->file) {
    printf("c acdc-trace: cannot write %s\n", pcTracePath.c_str());
    fflush(stdout);
    exit(1);
  }
  trs->buf.reserve(1u << 21);
  trs->buf.append("ACTR\x01", 5);
  traceVars(*this, *trs);
  traceSync();  // the clauses at the start of the search, after preprocessing: D0
  trs->buf.push_back('Z');
  trs->d0 = trs->added;
  trs->flush(true);
}

void Solver::traceCall() {
  if (!trs) return;
  AcdcTraceState& s = *trs;
  traceVars(*this, s);
  s.calls++;
  s.callId = lkCalls;
  const int n = trailRecord;
  int pre = 0;
  const int m = std::min((int)s.prevN.size(), n);
  while (pre < m && s.prevN[pre] == toInt(trail[pre])) pre++;
  s.buf.push_back('C');
  putU(s.buf, s.callId);
  putU(s.buf, (uint64_t)decisionLevel());
  putU(s.buf, (uint64_t)pre);
  putU(s.buf, (uint64_t)(n - pre));
  s.prevN.resize(n);
  for (int i = pre; i < n; i++) {
    s.prevN[i] = toInt(trail[i]);
    putU(s.buf, (uint64_t)s.prevN[i]);
  }
  s.needSync = true;
  s.flush(false);
}

void Solver::traceSync() {
  if (!trs) return;
  AcdcTraceState& s = *trs;
  traceVars(*this, s);
  // The database changes between calls, and inside a call when a clause is
  // strengthened (reduceClause) or an iset clause is added (learnIsetClause);
  // both change the number of literals of the database.
  if (!s.needSync && s.lastClLits == clauses_literals && s.lastLtLits == learnts_literals) return;
  s.syncs++;
  s.now.clear();
  // Every clause the propagation can use is in two watch lists; it is taken
  // once, from the list of its first watched literal. A clause that is deleted
  // but not yet cleaned out of the lists has mark 1 and is skipped.
  for (int l = 0; l < 2 * nVars(); l++) {
    const Lit p = toLit(l);
    for (int w = 0; w < 2; w++) {
      vec<Watcher>& ws = (w == 0) ? watches[p] : watches_bin[p];
      for (int k = 0; k < ws.size(); k++) {
        const Clause& c = ca[ws[k].cref];
        if (c.mark() == 1 || ~c[0] != p) continue;
        const uint64_t h = clauseHash(c);
        const int cnt = ++s.now[h];
        const auto it = s.prev.find(h);
        const int had = (it == s.prev.end()) ? 0 : it->second;
        if (cnt > had) {  // a clause that the file does not have yet
          s.buf.push_back('A');
          putHash(s.buf, h);
          putClause(s.buf, c);
          s.added++;
        }
      }
    }
  }
  for (const auto& kv : s.prev) {  // clauses that are gone
    const auto it = s.now.find(kv.first);
    const int has = (it == s.now.end()) ? 0 : it->second;
    for (int r = has; r < kv.second; r++) {
      s.buf.push_back('R');
      putHash(s.buf, kv.first);
      s.removed++;
    }
  }
  s.prev.swap(s.now);
  s.needSync = false;
  s.lastClLits = clauses_literals;
  s.lastLtLits = learnts_literals;
  s.flush(false);
}

void Solver::traceContradiction(int kind, Lit assumed, const vec<Lit>& group, const vec<Lit>& learned) {
  if (!trs) return;
  AcdcTraceState& s = *trs;
  traceVars(*this, s);
  const bool used = lkUsed;  // set by the trace-back, cleared by lkContradiction()
  s.seen++;
  if (used) s.seenUsed++;
  if (kind == 0 && !used) {
    s.unusedSeen++;
    if (s.unusedSeen % kTraceUnusedEvery != 0) return;
  }
  s.logged++;
  if (used) s.loggedUsed++;
  if (kind == 0) s.loggedGroups++;
  if (kind == 1) s.loggedFixes++;
  if (kind == 2) s.loggedUnits++;
  s.buf.push_back('K');
  putU(s.buf, s.callId);
  putU(s.buf, (uint64_t)kind);
  putU(s.buf, used ? 1 : 0);
  putU(s.buf, (uint64_t)toInt(assumed) + 1);
  putLits(s.buf, group);
  putLits(s.buf, learned);
  // The explanations of the iteration: the temporary clauses of the lookahead
  // mode, and a conflict of two literals, which has no clause.
  putU(s.buf, (uint64_t)(lkReasons.size() + lkConfl.size() + (lkBinMine ? 1 : 0)));
  for (size_t i = 0; i < lkReasons.size(); i++) putClause(s.buf, ca[lkReasons[i].second]);
  for (int i = 0; i < lkConfl.size(); i++) putClause(s.buf, ca[lkConfl[i]]);
  if (lkBinMine) {
    putU(s.buf, 2);
    putU(s.buf, (uint64_t)toInt(binConfl[0]));
    putU(s.buf, (uint64_t)toInt(binConfl[1]));
  }
  s.flush(false);
}

void Solver::traceClose() {
  if (!trs || !trs->file) return;
  AcdcTraceState& s = *trs;
  s.buf.push_back('T');
  const uint64_t fields[] = {lkCalls,     lkContras,    lkContrasUsed, s.seen,   s.seenUsed,
                             s.logged,    s.loggedUsed, s.loggedGroups, s.loggedFixes, s.loggedUnits,
                             s.d0,        s.syncs,      s.added,       s.removed, kTraceUnusedEvery};
  putU(s.buf, sizeof(fields) / sizeof(fields[0]));
  for (uint64_t f : fields) putU(s.buf, f);
  s.flush(true);
  gzclose(s.file);
  s.file = nullptr;
  printf("c acdc-trace {\"file\": \"%s\", \"calls\": %llu, \"contradictions\": %llu, \"used\": %llu, \"logged\": %llu, "
         "\"logged_used\": %llu, \"groups\": %llu, \"fixes\": %llu, \"units\": %llu, \"d0_clauses\": %llu, "
         "\"syncs\": %llu, \"clauses_added\": %llu, \"clauses_removed\": %llu, \"unused_sample\": %llu}\n",
         pcTracePath.c_str(), (unsigned long long)s.calls, (unsigned long long)s.seen, (unsigned long long)s.seenUsed,
         (unsigned long long)s.logged, (unsigned long long)s.loggedUsed, (unsigned long long)s.loggedGroups,
         (unsigned long long)s.loggedFixes, (unsigned long long)s.loggedUnits, (unsigned long long)s.d0,
         (unsigned long long)s.syncs, (unsigned long long)s.added, (unsigned long long)s.removed,
         (unsigned long long)kTraceUnusedEvery);
  fflush(stdout);
}
