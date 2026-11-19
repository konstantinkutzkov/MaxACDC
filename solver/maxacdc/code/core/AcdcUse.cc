// MaxACDC, C15 step 1 (13 Nov), C20 step 1 (16 Nov): the uses of the clauses
// that the encoder writes at the start (-acdc-use=<file>, with -acdc-encode;
// solver/PLAN.md, C15 and C20). The format of the file is described in
// solver/maxacdc/FORK.md and read by tools/analysis/c15_use.py and c20_stats.py.
//
// The functions below read the solver's state and change none of it, so the
// search is the same with and without the counters. Each clause gets a number
// in encAddClause (useAdd); its CRef is kept in useClauses and moved by
// relocAll. MaxCDCL changes clauses in place (vivification at the root, the
// substitution of equivalent literals), so the number follows a clause through
// the root steps; a clause that MaxCDCL removes is marked removed.

#include <cinttypes>
#include <cstdio>
#include <string>
#include <vector>

#include "core/Solver.h"

using namespace Minisat;

static inline int useDimacs(Lit p) { return sign(p) ? -(var(p) + 1) : (var(p) + 1); }

void Solver::useAdd(CRef cr, Lit pref, int bound, int nTerms, const vec<Lit>& ps) {
  UseClause u;
  u.cr = cr;
  u.pref = pref;
  u.bound = bound;
  u.nTerms = nTerms;
  for (int i = 0; i < ps.size(); i++) u.lits.push_back(ps[i]);
  u.removedAt = '-';
  u.rootSize = ps.size();
  for (int k = 0; k < USE_KINDS; k++) u.cnt[k] = 0;
  u.callStamp = (uint64_t)-1;
  useClauses.push_back(u);
  if ((size_t)cr >= useIdOf.size()) useIdOf.resize((size_t)cr + 1, 0);
  useIdOf[cr] = (int)useClauses.size();
}

// Called by relocAll after the clause lists have been moved, while ca is still
// the old arena: a removed clause is marked, the others get their new CRef.
void Solver::useReloc(ClauseAllocator& to) {
  size_t top = 0;
  for (size_t i = 0; i < useClauses.size(); i++) {
    UseClause& u = useClauses[i];
    if (u.cr == CRef_Undef) continue;
    if (ca[u.cr].mark() == 1) {
      u.cr = CRef_Undef;
      u.removedAt = useSearchStarted ? 's' : 'r';
      continue;
    }
    ca.reloc(u.cr, to);
    if ((size_t)u.cr + 1 > top) top = (size_t)u.cr + 1;
  }
  useIdOf.assign(top, 0);
  for (size_t i = 0; i < useClauses.size(); i++)
    if (useClauses[i].cr != CRef_Undef) useIdOf[useClauses[i].cr] = (int)i + 1;
}

// initialization() has saved the clauses that cancelUntilBeginning rebuilds,
// in the order of `clauses`; record where each clause of ours is.
void Solver::useSave() {
  useSavedPos.assign(useClauses.size(), -1);
  for (int i = 0; i < clauses.size(); i++) {
    int id = useIdOfCRef(clauses[i]);
    if (id >= 0) useSavedPos[id] = i;
  }
}

// cancelUntilBeginning has rebuilt the saved clauses in a new arena, in the
// same order: a clause of ours that was saved is clauses[its position] again
// (alive, also if the search had removed it); the others stay removed.
void Solver::useRestore() {
  size_t top = 0;
  for (size_t i = 0; i < useClauses.size(); i++) {
    UseClause& u = useClauses[i];
    int pos = i < useSavedPos.size() ? useSavedPos[i] : -1;
    if (pos >= 0 && pos < clauses.size()) {
      u.cr = clauses[pos];
      u.removedAt = '-';
      if ((size_t)u.cr + 1 > top) top = (size_t)u.cr + 1;
    } else
      u.cr = CRef_Undef;
  }
  useIdOf.assign(top, 0);
  for (size_t i = 0; i < useClauses.size(); i++)
    if (useClauses[i].cr != CRef_Undef) useIdOf[useClauses[i].cr] = (int)i + 1;
}

// The root steps are over (solve_, after initialization): the clauses they
// removed are marked, the sizes recorded.
void Solver::useSearchStart() {
  for (size_t i = 0; i < useClauses.size(); i++) {
    UseClause& u = useClauses[i];
    if (u.cr == CRef_Undef) {
      u.rootSize = 0;
      continue;
    }
    if (ca[u.cr].mark() == 1) {
      useIdOf[u.cr] = 0;
      u.cr = CRef_Undef;
      u.removedAt = 'r';
      u.rootSize = 0;
    } else
      u.rootSize = ca[u.cr].size();
  }
  useSearchStarted = true;
}

// The lookahead call ended in a conflict (a UB-cut): the clauses in the
// trace-backs of its contradictions count once each.
void Solver::useCallEnd() {
  useCuts++;
  for (size_t i = 0; i < useCallIds.size(); i++) useClauses[useCallIds[i]].cnt[USE_LK_CUT]++;
  useCallIds.clear();
}

void Solver::useWrite() {
  FILE* f = fopen(useCountPath.c_str(), "w");
  if (f == NULL) {
    printf("c acdc-use: cannot write %s\n", useCountPath.c_str());
    return;
  }
  // "conflicts 0" and the "# L" line: the L lines, the per-conflict counts of true literals,
  // were written with the native constraints only (removed in C21); kept so that the format of
  // the file and of the stdout line is unchanged.
  fprintf(f, "# acdc-use 1 (MaxACDC, C15 step 1)\n");
  fprintf(f, "# vars %d conflicts 0 calls %" PRIu64 " cuts %" PRIu64 " clauses %zu\n", nbOrignalVars, useCalls,
          useCuts, useClauses.size());
  fprintf(f,
          "# C id pref bound terms root_size end_size removed ms lk_forced lk_core1 lk_core2 lk_cut "
          "lk_aux ms_forced ms_aux | the clause as written\n");
  fprintf(f, "# L literal conflicts_true\n");
  // C20 (16 Nov): the constraints of -acdc-encode; pref 0 marks a clause several constraints share
  fprintf(f, "# formula hard %" PRIu64 " soft %" PRIu64 " aux_first %d aux %zu search_conflicts %" PRIu64 "\n",
          encFormulaHard, encFormulaSoft, (int)encAuxLo + 1, encAuxNeg.size(), conflicts);
  fprintf(f, "# K index pref bound terms weight form escapes (form: -1 one clause, 0 plain, 1 sequential, "
             "2 totalizer; bound and weight after dividing by the gcd of the weights)\n");
  fprintf(f, "# N: the same for a non-strict constraint of -acdc-nonstrict (C33); pref is its literal, -l_v\n");
  for (size_t k = 0; k < encCons.size(); k++) {
    const EncCon& e = encCons[k];
    fprintf(f, "%c %zu %d %d %d %d %d %d\n", e.ns ? 'N' : 'K', k, useDimacs(e.pref), e.bound, e.nTerms, e.weight,
            e.form, e.nEsc);
  }
  for (size_t i = 0; i < useClauses.size(); i++) {
    const UseClause& u = useClauses[i];
    char removed = u.removedAt;
    int endSize = 0;
    if (u.cr != CRef_Undef) {
      if (ca[u.cr].mark() == 1)
        removed = 's';
      else
        endSize = ca[u.cr].size();
    }
    fprintf(f, "C %zu %d %d %d %d %d %c", i, useDimacs(u.pref), u.bound, u.nTerms, u.rootSize, endSize, removed);
    for (int k = 0; k < USE_KINDS; k++) fprintf(f, " %" PRIu64, u.cnt[k]);
    fprintf(f, " |");
    for (size_t j = 0; j < u.lits.size(); j++) fprintf(f, " %d", useDimacs(u.lits[j]));
    fprintf(f, "\n");
  }
  fclose(f);
  printf("c acdc-use {\"clauses\": %zu, \"conflicts\": 0, \"calls\": %" PRIu64 ", \"cuts\": %" PRIu64 "}\n",
         useClauses.size(), useCalls, useCuts);
  fflush(stdout);
}

// C20 (17 Nov): -acdc-conflict-trail. One line per conflict of the search: the conflict's number, its
// kind (p: a clause false under propagation, s: the soft-conflict flag, l: the lookahead's bound), the
// upper bound and the decision level at that moment, and the value of each original variable (1, 0,
// or . for unassigned). tools/analysis/c20_trail.py checks the lines against the constraints.
void Solver::trailWrite(char kind) {
  static std::string vals;
  vals.resize(nbOrignalVars);
  for (Var v = 0; v < nbOrignalVars; v++) {
    lbool x = value(v);
    vals[v] = x == l_True ? '1' : (x == l_False ? '0' : '.');
  }
  fprintf(trailOut, "%" PRIu64 " %c %" PRId64 " %d %s\n", conflicts, kind, UB, decisionLevel(), vals.c_str());
}
