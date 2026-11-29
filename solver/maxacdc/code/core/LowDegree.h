// Exact projection of a WCNF variable onto at most two neighboring variables.
// Signed DIMACS literals and model indices are one-based. A zero weight denotes a hard clause.
#ifndef MAXACDC_LOW_DEGREE_H
#define MAXACDC_LOW_DEGREE_H

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

namespace MaxAcdcLowDegree {

struct Clause {
  std::vector<int> lits;
  uint64_t weight;
};

struct Step {
  int var;
  int degree;
  std::array<int, 2> neighbors;
  unsigned choices;  // bit r is the minimizing value at boundary assignment r
};

struct Reduction {
  uint64_t offset = 0;
  bool feasible = true;
  std::vector<Step> steps;

  void reconstruct(std::vector<uint8_t>& values) const {
    for (auto it = steps.rbegin(); it != steps.rend(); ++it) {
      unsigned row = 0;
      for (int j = 0; j < it->degree; ++j)
        row |= (values[it->neighbors[j]] != 0) << j;
      values[it->var] = (it->choices >> row) & 1u;
    }
  }
};

namespace detail {

using Cost = uint64_t;
static constexpr Cost impossible = std::numeric_limits<Cost>::max();

inline Cost add(Cost a, Cost b) {
  if (a == impossible || b == impossible) return impossible;
  // The native solver requires an original soft sum below its exclusive int64 bound.
  // Never wrap a finite cost or reinterpret an overflowing sum as a hard clause.
  if (b >= impossible - a) throw std::overflow_error("low-degree objective overflow");
  return a + b;
}

inline int variable(int lit) { return lit < 0 ? -lit : lit; }

struct Candidates {
  int first = 0, second = 0;
  bool present = false, inLongClause = false;

  void seeNeighbor(int v) {
    if (first < 0 || v == first || v == second) return;
    if (first == 0) first = v;
    else if (second == 0) second = v;
    else first = -1;  // at least three distinct neighbors
  }
};

// Preserve input order and polarity, remove duplicate literals and tautologies, and
// identify initial candidates without constructing any pair index for long clauses.
inline bool prepare(std::vector<Clause>& clauses, std::vector<Candidates>& info, Reduction& result) {
  std::vector<int8_t> polarity(info.size(), 0);
  size_t out = 0;
  for (size_t i = 0; i < clauses.size(); ++i) {
    Clause& c = clauses[i];
    size_t n = 0;
    bool tautology = false;
    for (int lit : c.lits) {
      const int v = variable(lit);
      assert(v > 0 && static_cast<size_t>(v) < info.size());
      const int sign = lit < 0 ? -1 : 1;
      if (polarity[v] == sign) continue;
      if (polarity[v] == -sign) { tautology = true; break; }
      polarity[v] = sign;
      c.lits[n++] = lit;
    }
    for (size_t j = 0; j < n; ++j) polarity[variable(c.lits[j])] = 0;
    if (tautology) continue;
    c.lits.resize(n);
    if (n == 0) {
      if (!c.weight) { result.feasible = false; return false; }
      result.offset = add(result.offset, c.weight);
      continue;
    }
    for (int lit : c.lits) {
      const int u = variable(lit);
      Candidates& v = info[u];
      v.present = true;
      if (n > 3) v.inLongClause = true;
      else if (!v.inLongClause && v.first >= 0)
        for (int other : c.lits)
          if (variable(other) != u) v.seeNeighbor(variable(other));
    }
    if (i != out) clauses[out] = std::move(c);
    ++out;
  }
  clauses.resize(out);
  return std::any_of(info.begin(), info.end(), [](const Candidates& v) {
    return v.present && !v.inLongClause && v.first >= 0;
  });
}

struct Edge {
  int a, b;
  std::array<Cost, 4> cost{};
  int triples = 0;
  bool binary = false, active = false;
};

using Triple = std::array<int, 3>;

struct TripleHash {
  size_t operator()(const Triple& t) const {
    size_t h = 0;
    for (int v : t) h ^= std::hash<int>()(v) + 0x9e3779b9u + (h << 6) + (h >> 2);
    return h;
  }
};

class Index {
  const std::vector<Candidates>& info;
  std::vector<Clause>& clauses;
  Reduction& result;
  std::vector<std::array<Cost, 2>> unary;
  std::vector<int> degree;
  std::vector<std::vector<size_t>> incident;
  std::vector<uint8_t> scheduled, gone;
  std::vector<int> queue;
  std::vector<Edge> edges;
  std::unordered_map<uint64_t, size_t> edgeIds;
  std::unordered_map<Triple, std::array<Cost, 8>, TripleHash> triples;

  static uint64_t key(int a, int b) {
    return (uint64_t(uint32_t(a)) << 32) | uint32_t(b);
  }

  // The lists retain old edge IDs. Each eliminated vertex walks its list just once;
  // in total this takes linear time even for stars that lose many neighbors.
  Edge& ensureEdge(int a, int b) {
    assert(a < b);
    auto entry = edgeIds.emplace(key(a, b), edges.size());
    if (entry.second) {
      edges.push_back(Edge{a, b});
      const size_t id = entry.first->second;
      if (!info[a].inLongClause) incident[a].push_back(id);
      if (!info[b].inLongClause) incident[b].push_back(id);
    }
    Edge& e = edges[entry.first->second];
    if (!e.active) { e.active = true; ++degree[a]; ++degree[b]; }
    return e;
  }

  void deactivate(Edge& e) {
    assert(e.active);
    e.active = false;
    --degree[e.a];
    --degree[e.b];
  }

  void indexClause(const Clause& c) {
    const size_t n = c.lits.size();
    if (n > 3) return;
    bool relevant = false;
    std::array<int, 3> literals{};
    for (size_t i = 0; i < n; ++i) {
      literals[i] = c.lits[i];
      if (!info[variable(literals[i])].inLongClause) relevant = true;
    }
    if (!relevant) return;
    std::sort(literals.begin(), literals.begin() + n,
              [](int a, int b) { return variable(a) < variable(b); });
    Triple scope{};
    unsigned row = 0;
    for (size_t i = 0; i < n; ++i) {
      scope[i] = variable(literals[i]);
      row |= unsigned(literals[i] < 0) << i;
    }
    const Cost penalty = c.weight ? c.weight : impossible;
    if (n == 1) {
      Cost& cell = unary[scope[0]][row];
      cell = add(cell, penalty);
    } else if (n == 2) {
      Edge& e = ensureEdge(scope[0], scope[1]);
      e.binary = true;
      e.cost[row] = add(e.cost[row], penalty);
    } else {
      auto entry = triples.emplace(scope, std::array<Cost, 8>{});
      if (entry.second)
        for (int j = 1; j < 3; ++j)
          for (int i = 0; i < j; ++i)
            if (!info[scope[i]].inLongClause || !info[scope[j]].inLongClause)
              ++ensureEdge(scope[i], scope[j]).triples;
      Cost& cell = entry.first->second[row];
      cell = add(cell, penalty);
    }
  }

  void schedule(int v) {
    if (!scheduled[v] && degree[v] <= 2 && !info[v].inLongClause && info[v].present) {
      scheduled[v] = 1;
      queue.push_back(v);
    }
  }

  // Represent h by one constant plus a clause for each non-minimal cell.
  // All such clauses share one scope and can contribute at most one penalty to
  // any assignment. A dummy boundary variable is removed before generating clauses.
  void emit(const Step& s, const std::array<Cost, 4>& h) {
    const int rows = 1 << s.degree;
    const Cost minimum = *std::min_element(h.begin(), h.begin() + rows);
    if (minimum == impossible) { result.feasible = false; return; }
    result.offset = add(result.offset, minimum);
    for (int row = 0; row < rows; ++row) {
      if (h[row] == minimum) continue;
      Clause c{{}, h[row] == impossible ? 0 : h[row] - minimum};
      bool representative = true;
      for (int j = 0; j < s.degree; ++j) {
        const int bit = 1 << j;
        bool depends = false;
        for (int r = 0; r < rows; ++r)
          if (h[r] != h[r ^ bit]) { depends = true; break; }
        if (depends) c.lits.push_back((row & bit) ? -s.neighbors[j] : s.neighbors[j]);
        else if (row & bit) representative = false;
      }
      if (representative) {
        indexClause(c);
        clauses.push_back(std::move(c));
      }
    }
  }

  void project(int v) {
    Step step{v, degree[v], {}, 0};
    size_t ids[2] = {};
    int n = 0;
    for (size_t id : incident[v]) {
      const Edge& e = edges[id];
      if (!e.active) continue;
      assert(n < step.degree);
      ids[n] = id;
      step.neighbors[n++] = e.a == v ? e.b : e.a;
    }
    assert(n == step.degree);
    if (n == 2 && step.neighbors[0] > step.neighbors[1]) {
      std::swap(step.neighbors[0], step.neighbors[1]);
      std::swap(ids[0], ids[1]);
    }

    Triple scope{v, step.neighbors[0], step.neighbors[1]};
    auto triple = triples.end();
    if (n == 2) {
      std::sort(scope.begin(), scope.end());
      triple = triples.find(scope);
    }
    std::array<Cost, 4> h{};
    for (int r = 0; r < (1 << n); ++r) {
      auto c = unary[v];
      for (int value = 0; value < 2; ++value) {
        for (int j = 0; j < n; ++j) {
          const Edge& e = edges[ids[j]];
          const int b = (r >> j) & 1;
          const int cell = (v == e.a) ? value + 2 * b : b + 2 * value;
          c[value] = add(c[value], e.cost[cell]);
        }
        if (triple != triples.end()) {
          unsigned cell = 0;
          for (unsigned j = 0; j < 3; ++j) {
            const unsigned bit = scope[j] == v ? value :
                ((r >> (scope[j] == step.neighbors[0] ? 0 : 1)) & 1);
            cell |= bit << j;
          }
          c[value] = add(c[value], triple->second[cell]);
        }
      }
      h[r] = std::min(c[0], c[1]);
      if (c[1] < c[0]) step.choices |= 1u << r;
    }

    for (int j = 0; j < n; ++j) deactivate(edges[ids[j]]);
    if (triple != triples.end()) {
      triples.erase(triple);
      const int a = step.neighbors[0], b = step.neighbors[1];
      if (!info[a].inLongClause || !info[b].inLongClause) {
        Edge& e = edges[edgeIds.at(key(a, b))];
        if (--e.triples == 0 && !e.binary) deactivate(e);
      }
    }
    gone[v] = 1;
    result.steps.push_back(step);
    emit(step, h);
    for (int j = 0; j < n; ++j) schedule(step.neighbors[j]);
  }

public:
  Index(const std::vector<Candidates>& info_, std::vector<Clause>& clauses_, Reduction& result_)
      : info(info_), clauses(clauses_), result(result_), unary(info.size()), degree(info.size()),
        incident(info.size()), scheduled(info.size()), gone(info.size()) {}

  void run() {
    for (const Clause& c : clauses) indexClause(c);
    for (size_t i = 1; i < info.size(); ++i) schedule(static_cast<int>(i));
    for (size_t i = 0; i < queue.size() && result.feasible; ++i) project(queue[i]);
    if (!result.feasible) return;
    // Every original or generated clause touching a projected variable was consumed
    // exactly once in its cost table. Keep all other clauses in their original order.
    clauses.erase(std::remove_if(clauses.begin(), clauses.end(), [&](const Clause& c) {
      if (c.lits.size() > 3) return false;
      return std::any_of(c.lits.begin(), c.lits.end(), [&](int lit) { return gone[variable(lit)]; });
    }), clauses.end());
  }
};

}  // namespace detail

// Input weights must fit the solver's signed objective bound. The clause array
// is only meaningful on a feasible return; global hard UNSAT may also be found later by search.
inline Reduction eliminate(int nvars, std::vector<Clause>& clauses) {
  Reduction result;
  std::vector<detail::Candidates> info(static_cast<size_t>(nvars) + 1);
  if (detail::prepare(clauses, info, result))
    detail::Index(info, clauses, result).run();
  return result;
}

}  // namespace MaxAcdcLowDegree
#endif
