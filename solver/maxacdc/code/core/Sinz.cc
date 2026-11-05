#include <algorithm>

#include "PrintFlags.h"
#include "Solver.h"

using namespace Minisat;

CRef Solver::createNattachClause(vec<Lit>& ps, bool learnt, uint32_t learntType,
                                 vec<CRef>& cs) {
  CRef cr = ca.alloc(ps, learnt);
#ifdef checkWrongOptValue
  checkClauseSol(cr);
#endif
  // for(int i=0; i<cs.size(); i++)
  //     assert(simplesubsume(ca[cr], ca[cs[i]]) != lit_Undef);
  ca[cr].mark(learntType);
  cs.push(cr);
  attachClause(cr);
#ifdef printNewClause
  static int nb = 0;
  if (cs == cardinalityC) {
    nb++;
    // if (UB==14)
    //     printf("c break\n");
    printf("c %3d: ", nb);
    for (int ii = 0; ii < ps.size(); ii++) printf("%d ", toInt(ps[ii]));
    printf("\nc %3d: ", nb);
    for (int ii = 0; ii < ps.size(); ii++) {
      if (auxiVar(var(ps[ii]))) {
        int i = softVarsOrd[var(ps[ii])];
        assert(var(activeSoftLits[i]) == var(ps[ii]));
        if (sign(ps[ii]))
          printf(" -y%d(%d) ", i, toInt(value(ps[ii])));
        else
          printf(" y%d(%d) ", i, toInt(value(ps[ii])));
      } else {
        assert(dynVar(var(ps[ii])));
        int sinzVarOrd = getSinzOrdFromDynVar(var(ps[ii]));
        int i = sinzVarsInd[sinzVarOrd].i, j = sinzVarsInd[sinzVarOrd].j;
        if (sign(ps[ii]))
          printf(" -s_%d_%d(%d) ", i, j, toInt(value(ps[ii])));
        else
          printf(" s_%d_%d(%d) ", i, j, toInt(value(ps[ii])));
      }
    }
    printf("\n\n");
  }
#endif
  return cr;
}

// p is a falsified soft lit (p == ¬xi here)
// implement ¬xi v s_i0, ¬xi v ¬s_{i-1, k-1}, ¬xi v ¬s_{i-1, j-1} v sij
// The sequential counter encoding, see paper "Towards an Optimal CNF Encoding
// of Boolean Cardinality Constraints" by Sinz
CRef Solver::sinzReasoningForSoftLit(Lit p) {
  assert(value(p) == l_False);
  vec<Lit> ps;

  int i = softVarsOrd[var(p)], j;

  // make sure that s_iminus1_kminus1 is assigned true, why?
  if (i >= curK) {
    // handle clause ¬xi v ¬s_{i-1, k-1} for forbidding overflow in row i
    Var s_iminus1_kminus1 = sinzVars[getSindex(i - 1, curK - 1, sinzK)];
    if (value(s_iminus1_kminus1) == l_True) {
      // ¬xi v ¬s_{i-1, k-1} is falsified because s_{i-1, k-1} is true
      // recall s_{i-1, curK-1}=1 if x0+...+x_{curK-1}>curK-1 (i.e, equal to
      // curK) adding xi=1 makes a conflict
      ps.clear();
      ps.push(p);
      ps.push(~mkLit(s_iminus1_kminus1));
      return createNattachClause(ps, true, CORE, cardinalityC);
    } else if (value(s_iminus1_kminus1) == l_Undef) {
      ps.clear();
      ps.push(~mkLit(s_iminus1_kminus1));
      ps.push(p);
      CRef cr = createNattachClause(ps, true, CORE, cardinalityC);
      uncheckedEnqueue(ps[0], level(var(ps[1])), cr);
    }
  }

  // why?
  if (i == activeSoftLits.size() - 1) return CRef_Undef;

  // search for the biggest j such that s_{i-1, j-1} that is true
  // to handle ¬xi v ¬s_{i-1, j-1} v sij (¬xi v s_i0 when j=0)
  for (j = 0; j < curK && j < i; j++)
    if (value(sinzVars[getSindex(i - 1, j, sinzK)]) != l_True) break;
  // j==curK means value(s_{i-1, k-1})==l_True, but ¬xi v ¬s_{i-1, k-1} is
  // already handled if i==0, then j==0
  assert(j < curK &&
         (j == 0 || value(sinzVars[getSindex(i - 1, j - 1, sinzK)]) == l_True));
  Var sij = sinzVars[getSindex(i, j, sinzK)];
  if (value(sij) == l_True) return CRef_Undef;
  if (j == 0) {  // including the case i=0
    Var si0 = sinzVars[getSindex(i, 0, sinzK)];
    // create clause ¬xi v si0
    ps.clear();
    ps.push(mkLit(si0));
    ps.push(p);
    CRef cr = createNattachClause(ps, true, CORE, cardinalityC);
    if (value(si0) == l_Undef) {
      uncheckedEnqueue(ps[0], level(var(ps[1])), cr);
      return CRef_Undef;
    } else {
      assert(value(si0) == l_False);
      return cr;
    }
  } else {
    assert(i > 0);
    Var s_iminus1_jminus1 = sinzVars[getSindex(i - 1, j - 1, sinzK)];
    assert(value(s_iminus1_jminus1) == l_True);
    if (trailIndex(var(p)) < trailIndex(s_iminus1_jminus1))
      return CRef_Undef;  // leave s_iminus1_jminus1 to treat this case
    ps.clear();
    ps.push(mkLit(sij));
    ps.push(p);
    ps.push(~mkLit(s_iminus1_jminus1));
    if (value(sij) == l_False) {
      // ¬xi v ¬s_{i_1, j-1} v sij is falsified
      int minLevel = level(var(ps[0])), min_i = 0;
      if (minLevel > level(var(ps[1]))) {
        minLevel = level(var(ps[1]));
        min_i = 1;
      };
      if (minLevel > level(var(ps[2]))) {
        minLevel = level(var(ps[2]));
        min_i = 2;
      };
      if (min_i != 2) std::swap(ps[2], ps[min_i]);
      return createNattachClause(ps, true, CORE, cardinalityC);
    } else {
      assert(value(sij) == l_Undef);
      if (level(var(ps[1])) < level(var(ps[2]))) std::swap(ps[1], ps[2]);
      CRef cr = createNattachClause(ps, true, CORE, cardinalityC);
      uncheckedEnqueue(ps[0], level(var(ps[1])), cr);
      return CRef_Undef;
    }
  }
}

// Forward reasoning: if sik=1, then x_{i+1}=0 (otherwise x0+...+x_{i+1}>k);
//  and if sij=1, then s_{i+1, j}=1
// if sij=1 and x_{i+1}=1, then s_{i+1, j+1}=1
//  if these conditions are not satisfied, then a conflict occurs
//  handle clauses ¬sij v s_{i+1, j} (including j=0), ¬x_{i+1} v ¬sij v s_{i+1,
//  j+1}, ¬x_{i+1} v ¬sik (including i+1=n-1, the last soft lit, i starting from
//  0)
CRef Solver::sinzReasoningForDynLitTrue(Lit litSij) {  // value(litSij)==l_True
  assert(value(litSij) == l_True);
  vec<Lit> ps;
  // find i and j such that mkLit(sij)=litSij (recall sij=1 iff x0+x1+...+xi>j)
  int sinzVarOrd = getSinzOrdFromDynVar(var(litSij));
  int i = sinzVarsInd[sinzVarOrd].i, j = sinzVarsInd[sinzVarOrd].j;
  assert(i >= j);
  assert(i < activeSoftLits.size() - 1);
  assert(var(litSij) == sinzVars[getSindex(i, j, sinzK)]);
  Lit softLit = activeSoftLits[i + 1];  // softLit==x_{i+1}
  if (j == curK - 1) {
    // handle ¬x_{i+1} v ¬s_{i, k-1} (softLit==x_{i+1})
    if (value(softLit) != l_False) {
      ps.clear();
      ps.push(~softLit);
      ps.push(~litSij);
      CRef cr = createNattachClause(ps, true, CORE, cardinalityC);
      if (value(softLit) == l_True) {  // ¬x_{i+1} v ¬sik is falsified
        return cr;
      } else {  // if (value(softLit)==l_Undef) {
        uncheckedEnqueue(ps[0], level(var(litSij)), cr);
      }
    }
  }
  if (i == activeSoftLits.size() - 2)  // s_nj (i+1=n) is not defined
    return CRef_Undef;
  // for(int k=i+1; k<activeSoftLits.size()-1; k++) {
  // handle ¬sij v s_{i+1, j} (including j=0 and j=curK-1)
  Var s_iplus1_j = sinzVars[getSindex(i + 1, j, sinzK)];
  if (value(s_iplus1_j) != l_True) {
    if (value(s_iplus1_j) == l_False) {
      binConfl[0] = ~litSij;
      binConfl[1] = mkLit(s_iplus1_j);
      binConflCRef = CRef_Undef;
      return CRef_Bin;
    } else {
      CRef cr = reason(var(litSij));
      if (cr == CRef_Undef) {
        ps.clear();
        ps.push(mkLit(s_iplus1_j));
        ps.push(~litSij);
        cr = createNattachClause(ps, true, CORE, cardinalityC);
      }
      uncheckedEnqueue(mkLit(s_iplus1_j), level(var(litSij)), cr);
    }
  }
  // else
  //     break;
  //}
  if (j == curK - 1) return CRef_Undef;
  // handle ¬x_{i+1} v ¬sij v s_{i+1, j+1}
  Var s_iplus1_jplus1 = sinzVars[getSindex(i + 1, j + 1, sinzK)];
  if (value(softLit) != l_False && value(s_iplus1_jplus1) != l_True &&
      (value(softLit) != l_Undef || value(s_iplus1_jplus1) != l_Undef)) {
    if (value(softLit) == l_True && value(s_iplus1_jplus1) == l_False) {
      if (trailIndex(var(litSij)) < trailIndex(s_iplus1_jplus1) ||
          trailIndex(var(litSij)) < trailIndex(var(softLit)))
        return CRef_Undef;
      ps.clear();
      ps.push(~softLit);
      ps.push(~litSij);
      ps.push(mkLit(s_iplus1_jplus1));
      int minLevel = level(var(ps[0])), min_i = 0;
      if (minLevel > level(var(ps[1]))) {
        minLevel = level(var(ps[1]));
        min_i = 1;
      };
      if (minLevel > level(var(ps[2]))) {
        minLevel = level(var(ps[2]));
        min_i = 2;
      };
      if (min_i != 2) std::swap(ps[2], ps[min_i]);
      if (level(var(ps[0])) < level(var(ps[1]))) std::swap(ps[1], ps[0]);
      return createNattachClause(ps, true, CORE, cardinalityC);
    } else if (value(softLit) == l_Undef) {
      assert(value(s_iplus1_jplus1) == l_False);
      if (trailIndex(var(litSij)) < trailIndex(s_iplus1_jplus1))
        return CRef_Undef;
      ps.clear();
      ps.push(~softLit);
      ps.push(~litSij);
      ps.push(mkLit(s_iplus1_jplus1));
      if (level(var(ps[1])) < level(var(ps[2]))) std::swap(ps[2], ps[1]);
      CRef cr = createNattachClause(ps, true, CORE, cardinalityC);
      uncheckedEnqueue(ps[0], level(var(ps[1])), cr);
    } else {
      assert(value(s_iplus1_jplus1) == l_Undef && value(softLit) == l_True);
      if (trailIndex(var(litSij)) < trailIndex(var(softLit))) return CRef_Undef;
      ps.clear();
      ps.push(mkLit(s_iplus1_jplus1));
      ps.push(~softLit);
      ps.push(~litSij);
      if (level(var(ps[2])) > level(var(ps[1]))) std::swap(ps[1], ps[2]);
      CRef cr = createNattachClause(ps, true, CORE, cardinalityC);
      uncheckedEnqueue(ps[0], level(var(ps[1])), cr);
    }
  }
  return CRef_Undef;
}

// backward reasoning: if s_i0=0, then xi=0; if sij=0, then s_{i-1, j}=0
// if sij=0 and s_{i-1, j-1}=1, then x_i=0;
// if sij=0 and x_i=1, then s_{i-1, j-1}=0
// if these condition is not satisfied, then a conlfict occurs
// handle clauses  ¬xi v si0, including i=0
//  and then for i>0, ¬s_{i-1, j} v sij (including j=0) and ¬xi v {i-1, j-1} v
//  sij
CRef Solver::sinzReasoningForDynLitFalse(
    Lit litSij) {  // value(litSij)==l_False
  assert(value(litSij) == l_False);
  vec<Lit> ps;
  // find i and j in sij=p (recall sij=1 iff x0+x1+...+xi>j)
  int sinzVarOrd = getSinzOrdFromDynVar(var(litSij));
  int i = sinzVarsInd[sinzVarOrd].i, j = sinzVarsInd[sinzVarOrd].j;
  assert(i >= j);
  assert(var(litSij) == sinzVars[getSindex(i, j, sinzK)]);
  assert(i < activeSoftLits.size() - 1);
  Lit softLit = activeSoftLits[i];  // softLit==x_i
  if (j == 0) {
    // handle ¬x_i v si0 (softLit=x_i, including i=0)
    if (value(softLit) != l_False) {
      ps.clear();
      ps.push(~softLit);
      ps.push(litSij);
      CRef cr = createNattachClause(ps, true, CORE, cardinalityC);
      if (value(softLit) == l_True)  // ¬x_i v ¬si0 is falsified
        return cr;
      else
        uncheckedEnqueue(ps[0], level(var(ps[1])), cr);
    }
  }
  if (i == 0) return CRef_Undef;
  // handle ¬s_{i-1, j} v sij (including j=0 and j=sinzK-1)
  if (i > j) {
    // for(int k=i-1; k>=j; k--) {
    Var s_iminus1_j = sinzVars[getSindex(i - 1, j, sinzK)];
    if (value(s_iminus1_j) != l_False) {
      if (value(s_iminus1_j) == l_True) {
        binConfl[0] = ~mkLit(s_iminus1_j);
        binConfl[1] = litSij;
        binConflCRef = CRef_Undef;
        return CRef_Bin;
      } else {
        CRef cr = reason(var(litSij));
        if (cr == CRef_Undef) {
          ps.clear();
          ps.push(~mkLit(s_iminus1_j));
          ps.push(litSij);
          cr = createNattachClause(ps, true, CORE, cardinalityC);
        }
        uncheckedEnqueue(~mkLit(s_iminus1_j), level(var(litSij)), cr);
      }
    }
    //}
  }
  if (j == 0) return CRef_Undef;
  // handle ¬x_i v ¬s_{i-1, j-1} v s_ij for i>0 and j>0
  Var s_iminus1_jminus1 = sinzVars[getSindex(i - 1, j - 1, sinzK)];
  if (value(softLit) != l_False && value(s_iminus1_jminus1) != l_False &&
      (value(softLit) != l_Undef || value(s_iminus1_jminus1) != l_Undef)) {
    if (value(softLit) == l_True && value(s_iminus1_jminus1) == l_True) {
      if (trailIndex(var(litSij)) < trailIndex(s_iminus1_jminus1) ||
          trailIndex(var(litSij)) < trailIndex(var(softLit)))
        return CRef_Undef;
      ps.clear();
      ps.push(~softLit);
      ps.push(~mkLit(s_iminus1_jminus1));
      ps.push(litSij);
      int minLevel = level(var(ps[0])), min_i = 0;
      if (minLevel > level(var(ps[1]))) {
        minLevel = level(var(ps[1]));
        min_i = 1;
      };
      if (minLevel > level(var(ps[2]))) {
        minLevel = level(var(ps[2]));
        min_i = 2;
      };
      if (min_i != 2) std::swap(ps[2], ps[min_i]);
      if (level(var(ps[0])) < level(var(ps[1]))) std::swap(ps[1], ps[0]);
      return createNattachClause(ps, true, CORE, cardinalityC);
    } else if (value(softLit) == l_Undef) {
      assert(value(s_iminus1_jminus1) == l_True);
      if (trailIndex(var(litSij)) < trailIndex(s_iminus1_jminus1))
        return CRef_Undef;
      ps.clear();
      ps.push(~softLit);
      ps.push(~mkLit(s_iminus1_jminus1));
      ps.push(litSij);
      if (level(var(ps[1])) < level(var(ps[2]))) std::swap(ps[2], ps[1]);
      CRef cr = createNattachClause(ps, true, CORE, cardinalityC);
      uncheckedEnqueue(ps[0], level(var(ps[1])), cr);
    } else {
      assert(value(s_iminus1_jminus1) == l_Undef && value(softLit) == l_True);
      if (trailIndex(var(litSij)) < trailIndex(var(softLit))) return CRef_Undef;
      ps.clear();
      ps.push(~mkLit(s_iminus1_jminus1));
      ps.push(~softLit);
      ps.push(litSij);
      if (level(var(ps[1])) < level(var(ps[2]))) std::swap(ps[2], ps[1]);
      CRef cr = createNattachClause(ps, true, CORE, cardinalityC);
      uncheckedEnqueue(ps[0], level(var(ps[1])), cr);
    }
  }
  return CRef_Undef;
}

void Solver::addCardLits(vec<Lit>& out_learnt, int& btLevel, int& lbd) {
  return;
  if (cardinalityC.size() == 0) return;
  vec<Var> seens;
  seens.clear();
  int maxi = 0, nb = 0;
  for (int i = 0; i < activeSoftLits.size(); i++) {
    Var v = var(activeSoftLits[i]);
    if (inCore[v] != NON && (!cores[inCore[v]].disable) &&
        getCoreLock(inCore[v]) > 0)
      break;
    else if (value(activeSoftLits[i]) == l_True) {
      seen[var(activeSoftLits[i])] = 1;
      seens.push(var(activeSoftLits[i]));
      maxi = i;
      nb++;
    }
  }
  if (nb > 1) {
    int nb2 = 0;
    for (int i = 0; i < out_learnt.size(); i++)
      if (seen[var(out_learnt[i])]) nb2++;
    if (nb2 > 1) {
      Var cardVar = sinzVars[getSindex(maxi, nb - 1, sinzK)];
      assert(value(cardVar) == l_True);
      int i, j;
      if (seen[var(out_learnt[0])] &&
          level(var(out_learnt[0])) == level(cardVar))
        out_learnt[0] = ~mkLit(cardVar);
      if ((!seen[var(out_learnt[0])] &&
           level(var(out_learnt[0])) > level(cardVar)) ||
          (seen[var(out_learnt[0])] &&
           level(var(out_learnt[0])) == level(cardVar))) {
        seen[cardVar] = 1;
        seens.push(cardVar);
        for (i = 1, j = 1; i < out_learnt.size(); i++)
          if (!seen[var(out_learnt[i])]) out_learnt[j++] = out_learnt[i];
        out_learnt.shrink(i - j);
        if (var(out_learnt[0]) != cardVar) out_learnt.push(~mkLit(cardVar));
        lbd = computeLBD(out_learnt);
        int max_i = 1;
        // Find the first literal assigned at the next-highest level:
        for (int i = 2; i < out_learnt.size(); i++)
          if (level(var(out_learnt[i])) > level(var(out_learnt[max_i])))
            max_i = i;
        // Swap-in this literal at index 1:
        Lit p = out_learnt[max_i];
        out_learnt[max_i] = out_learnt[1];
        out_learnt[1] = p;
        btLevel = level(var(p));
      }
    }
  }
  for (int i = 0; i < seens.size(); i++) seen[seens[i]] = 0;
}

// n is the number of soft lits: x0+...+x{n-1}<=k
int Solver::getSindex(int i, int j, int k) {
  return (i < k) ? i * (i + 1) / 2 + j : k * (k + 1) / 2 + (i - k) * k + j;
}

Var Solver::getSinzVar(int i, int j, int k) {
  return sinzVars[getSindex(i, j, k)];
}

// Create auxiliary variables for the sequential counter encoding,
// and map them to the corresponding index in Sinz's paper
void Solver::mapVars2SinzIndex(int k, int n) {
  sinzVars.clear();
  sinzVarsInd.clear();
  for (int i = 0; i < n - 1; i++)
    for (int j = 0; j < k && j <= i; j++) {
      Var v = newAuxiVarForCardinality();
      sinzVars.push(v);
      int sinzOrd = getSinzOrdFromDynVar(v);
      sinzVarsInd.growTo(sinzOrd + 1);
      sinzVarsInd[sinzOrd] = mkSinzIndex(i, j);
    }
}

// If: 1. the number of soft literals remains unchanged (n is constant);
//     2. k has decreased (the constraint is tighter);
//     3. encoding already exists.
// Then: Previous encoding can be reused.
bool Solver::reuseLastEncoding(int oldn, int k, int& oldk, int k4card) {
  int index5 = getSindex(oldn - 2, k - 1, k4card);
  if (value(mkLit(sinzVars[index5])) == l_True)
    uncheckedEnqueue(~activeSoftLits.last());

  for (int j = k; j < oldk; j++)
    for (int i = j; i < oldn - 1; i++) {
      Lit p = mkLit(getSinzVar(i, j, k4card));
      assert(value(p) != l_True);
      if (value(p) == l_Undef) uncheckedEnqueue(~p);
    }
  if (lPropagate() != CRef_Undef) return false;

  if (verbosity >= 1) {
    printf(
        "c inheritance of cardinality encoding oldn=%d, n=%d, oldk=%d, k=%d\n",
        oldn, activeSoftLits.size(), oldk, k);
  }
  oldk = k;
  return true;
}

void Solver::cleanLastEncoding() {
  for (int i = 0; i < cardinalityC.size(); i++) removeClause(cardinalityC[i]);
  cardinalityC.clear();
  collectDynVars();
  watches.cleanAll();
  watches_bin.cleanAll();
  checkGarbage();
}

// create clause ¬x1 v s_11 (clause 1st)
// if x1=true, then s_11 must be true
void Solver::addConstraint1(vec<Lit>& ps, int k) {
  ps.clear();
  ps.push(~activeSoftLits[0]);
  ps.push(mkLit(sinzVars[getSindex(0, 0, k)]));
  CRef cr = ca.alloc(ps, true);
  cardinalityC.push(cr);
  attachClause(cr);
  ca[cr].mark(CORE);
}

// add the sequential counter encoding clauses
void Solver::addCardinalityConstraintsClauses(int k, int n) {
  vec<Lit> ps;
  CRef cr = CRef_Undef;

  for (int i = k; i < n; i++) {
    // i here corresponds to i+1 in Sinz's paper, because i here begins from 0
    // x0+x1+...+xi can be larger than k only when i>=k
    // if i<k, then x0+x1+...+xi <= k, and there is no overflow,
    // i.e., if i<k, s_{i-1, k-1}=0, x0+x1+...+x_{i-1} <= k-1
    // create clause ¬xi v ¬s_{i-1, k-1} for forbidding overflow in row i
    // if s_{i-1, k-1}=1, i.e. x0+...x_{i-1} > k-1. In this case, x_i must be 0
    // if xi=1, then x0+...x_{i-1} must not be > k-1, i.e. s_{i-1, k-1} must be
    // 0
    int index = getSindex(i - 1, k - 1, k);  // for s_{i-1, k-1}
    ps.clear();
    ps.push(~activeSoftLits[i]);
    ps.push(~mkLit(sinzVars[index]));
    CRef cr = ca.alloc(ps, true);
    cardinalityC.push(cr);
    attachClause(cr);
    ca[cr].mark(CORE);
  }

  // create clause ¬x0 v s_00 (clause 1st)
  addConstraint1(ps, k);

  for (int i = 1; i < n - 1; i++) {
    // For the first column (column 0 (index begins from 0))
    // create clause ¬xi v si0 (clause 3rd)
    ps.clear();
    ps.push(~activeSoftLits[i]);
    ps.push(mkLit(sinzVars[getSindex(i, 0, k)]));
    cr = ca.alloc(ps, true);
    cardinalityC.push(cr);
    attachClause(cr);
    ca[cr].mark(CORE);
    // create clause ¬s_{i-1,0} v si0 (clause 4th)
    ps.clear();
    ps.push(~mkLit(sinzVars[getSindex(i - 1, 0, k)]));
    ps.push(mkLit(sinzVars[getSindex(i, 0, k)]));
    cr = ca.alloc(ps, true);
    cardinalityC.push(cr);
    attachClause(cr);
    ca[cr].mark(CORE);
    if (i >= k) {
      // i here corresponds to i+1 in Sinz's paper, because i here begins from 0
      // x0+x1+...+xi can be larger than k only when i>=k
      // if i<k, then x0+x1+...+xi <= k, and there is no overflow,
      // i.e., if i<k, s_{i-1, k-1}=0, x0+x1+...+x_{i-1} <= k-1
      // create clause ¬xi v ¬s_{i-1, k-1} (clause 7th) for forbidding overflow
      // in row i if s_{i-1, k-1}=1, i.e. x0+...x_{i-1} > k-1. In this case, x_i
      // must be 0 if xi=1, then x0+...x_{i-1} must not be > k-1, i.e. s_{i-1,
      // k-1} must be 0
      int index = getSindex(i - 1, k - 1, k);  // for s_{i-1, k-1}
      ps.clear();
      ps.push(~activeSoftLits[i]);
      ps.push(~mkLit(sinzVars[index]));
      cr = ca.alloc(ps, true);
      cardinalityC.push(cr);
      attachClause(cr);
      ca[cr].mark(CORE);
    }

    for (int j = 1; j < k && j <= i; j++) {
      // create clause ¬xi v ¬s_{i-1, j-1} v sij (clause 5th)
      ps.clear();
      ps.push(~activeSoftLits[i]);
      int index1 = getSindex(i - 1, j - 1, k);
      int index2 = getSindex(i, j, k);
      ps.push(~mkLit(sinzVars[index1]));
      ps.push(mkLit(sinzVars[index2]));
      cr = ca.alloc(ps, true);
      cardinalityC.push(cr);
      attachClause(cr);
      ca[cr].mark(CORE);
      if (j < i) {
        // create clause ¬s_{i-1, j} v sij (clause 6th)
        int index3 = getSindex(i - 1, j, k);
        int index4 = getSindex(i, j, k);
        ps.clear();
        ps.push(~mkLit(sinzVars[index3]));
        ps.push(mkLit(sinzVars[index4]));
        cr = ca.alloc(ps, true);
        cardinalityC.push(cr);
        attachClause(cr);
        ca[cr].mark(CORE);
      }
    }
  }
  // create clause ¬x_{n-1} v ¬s_{n-2,k-1} (clause 8th)
  int index5 = getSindex(n - 2, k - 1, k);
  ps.clear();
  ps.push(~activeSoftLits.last());
  ps.push(~mkLit(sinzVars[index5]));
  cr = ca.alloc(ps, true);
  cardinalityC.push(cr);
  attachClause(cr);
  ca[cr].mark(CORE);
}

// create cardinality clauses for a set of soft clauses such that the sum of
// these lits <= k using the Sequential Counter method of Sinz precondition:
// activeSoftLits.size() > k > 0 sinzVars defines s_ij=1 iff x1+...+xi>=j
// Let n=activeSoftLits.size(). Vars are arranged by row
// but all indexes begin from 0. So, the above indexs should be decreased by 1.
// So, s_ij=1 iff x0+...+xi>j
// Row i is terminated by min(i, k-1)
// Example: k=5, n=8, the number between the parentheses following s_ij indicate
// the index of s_ij in sinzVars, computed as i(i+1)/2+j for i<k, and
// k(k+1)/2+(i-k)*k+j for i>=k. The advantage of this order is that
// the position of a Sinz var is independent of n, the number of soft lits
// s_00 (0)
// s_10 (1)  s_11 (2)
// s_20 (3)  s_21 (4)  s_22 (5)
// s_30 (6)  s_31 (7)  s_32 (8)  s_33 (9)
// s_40 (10) s_41 (11) s_42 (12) s_43 (13) s_44 (14)
// s_50 (15) s_51 (16) s_52 (17) s_53 (18) s_54 (19)
// s_60 (20) s_61 (21) s_62 (22) s_63 (23) s_64 (24)
bool Solver::addCardinalityConstraints(vec<Lit>& activeSoftLits, int k) {
  static int oldn = 0;
  static int oldk = 0;
  static int k4card = 0;  // k used for generated sinzVars

  assert(decisionLevel() == 0);
  curK = k;
  if (oldn == activeSoftLits.size() && k < oldk && cardinalityC.size() > 0) {
    return reuseLastEncoding(oldn, k, oldk, k4card);
  }
  oldn = activeSoftLits.size();
  oldk = k;

  cleanLastEncoding();

  int n = activeSoftLits.size();
  mapVars2SinzIndex(k, n);

  k4card = k;
  sinzK = k;
  sinzN = n;
  return true;

  addCardinalityConstraintsClauses(k, n);
  return true;
}

Var Solver::newAuxiVarForCardinality() {
  Var v = newAuxiVar();
  activity_CHB[v] = 0;
  activity_VSIDS[v] = 0;
  assigns[v] = l_Undef;
  assert(!auxiVar(v));
  setDecisionVar(v, true);
  return v;
}

// Decide whether to add cardinality constraints for the current UB
bool Solver::shouldAddCardinalityConstraints(int& nbFalse) {
  static int64_t prevUB = 0;

  // Skip if UB is 1 or unchanged
  if (UB == 1 || UB == prevUB) return false;

  prevUB = UB;

  // Collect active soft literals and store their order in softVarsOrd
  activeSoftLits.clear();
  for (int i = 0; i < allSoftLitsForCardC.size(); i++) {
    Lit p = allSoftLitsForCardC[i];
    softVarsOrd.growTo(var(p) + 1, -1);
    if (value(p) == l_Undef) {
      softVarsOrd[var(p)] = activeSoftLits.size();
      activeSoftLits.push(~p);
    } else {
      softVarsOrd[var(p)] = -1;
      if (value(allSoftLitsForCardC[i]) == l_False) nbFalse++;
    }
  }

  bool res = true;
  if (activeSoftLits.size() < 2) res = false;
  if (UB - 1 - nbFalse < 1) res = false;  // can be hardened?
  if (activeSoftLits.size() <= UB - 1 - nbFalse)
    res = false;  // UB unreachable?
  if (activeSoftLits.size() * (UB - 1 - nbFalse) > 10000)
    res = false;  // too large encoding?
  // if (activeSoftLits.size() > 200) res = false;  // too large encoding?
  if (!res) {
    sinzVars.clear();
    return false;
  }
  return true;
}

// create clauses for ¬x1 + ¬x2 + ... + ¬xn <= k
// Precondition: n>k>0
// Should be called only at the root of the search tree
bool Solver::addCardinalityConstraints() {
  int nbFalse = 0;
  if (!shouldAddCardinalityConstraints(nbFalse)) return true;

  // if (!addCardinalityConstraints(activeSoftLits, UB - 1 - nbFalse))
  //   return false;

  if (activeSoftLits.size() <= 200) {
    if (!addCardinalityConstraints(activeSoftLits, UB - 1 - nbFalse))
      return false;
  } else
    sinzVars.clear();

  if (verbosity >= 1) {
    printf("\nc activeSoftLits %d, Cardinality clauses: %d for UB %" PRIu64
           ", nbFalse %d\n",
           activeSoftLits.size(), cardinalityC.size(), UB, nbFalse);
  }

  rebuildOrderHeap();
  return true;
}