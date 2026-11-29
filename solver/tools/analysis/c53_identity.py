#!/usr/bin/env python3
"""Install a read-only, opt-in C53 identity observer into a temporary build tree.

Pass either a source directory or its core/AcdcUse.cc file. Set
MAXACDC_PREP_IDENTITY=1 during the run to print 'c prep-identity <hex>'.
Unset it for timing. The word-wise FNV checksum is a regression check, not a
cryptographic proof or serialization of every solver field. The observer reads
ordered clause databases (active entries only, clause provenance, literals),
root trail, eliminated variable IDs and reconstruction stack, representative
map and equivalence order, active soft literal objective and constant components.
It omits watch lists, solver activity tables, proof/branching history, allocator
addresses, timestamps, and any transitional solver-local state. The extra
CPU in an identity run is included in c prep.total.
"""
import argparse
from pathlib import Path
import tempfile

BODY = r'''
  // C53 temporary validation observer: read the start-of-search state only.
  const char* prepIdentity = std::getenv("MAXACDC_PREP_IDENTITY");
  if (prepIdentity && prepIdentity[0] == '1') {
    uint64_t digest = UINT64_C(14695981039346656037);
    auto word = [&](uint64_t w) {
      digest ^= w;
      digest *= UINT64_C(1099511628211);
    };
    auto db = [&](uint64_t tag, const vec<CRef>& refs) {
      word(tag);
      for (int i = 0; i < refs.size(); ++i) {
        const CRef cr = refs[i];
        if (removed(cr)) continue;
        const Clause& c = ca[cr];
        word(c.size()); word(c.learnt()); word(c.acdc());
        for (int j = 0; j < c.size(); ++j) word(toInt(c[j]));
      }
      word(UINT64_MAX);
    };
    auto lits = [&](const vec<Lit>& ls) {
      word(ls.size());
      for (int i = 0; i < ls.size(); ++i) word(toInt(ls[i]));
    };
    word(nVars());
    db(1, clauses); db(2, learnts_core); db(3, learnts_tier2);
    db(4, learnts_local); db(5, cardinalityC); db(6, hardens); db(7, isetClauses);
    lits(trail);
    word(eliminatedVars.size());
    for (int i = 0; i < eliminatedVars.size(); ++i) word(eliminatedVars[i]);
    word(elimclauses.size());
    for (int i = 0; i < elimclauses.size(); ++i) word(elimclauses[i]);
    lits(equivLits); lits(rpr); lits(allSoftLits);
    word(solutionCost); word(fixedCostBySearch); word(derivedCost); word(nbCompSoftLitPairs);
    std::printf("c prep-identity %016" PRIx64 "\n", digest);
  }
'''

def apply(root):
    root = Path(root).resolve(strict=True)
    options = (root, root / 'core/AcdcUse.cc', root / 'code/core/AcdcUse.cc',
               root / 'solver/maxacdc/code/core/AcdcUse.cc')
    path = next((p.resolve() for p in options if p.name == 'AcdcUse.cc' and p.is_file()), None)
    if path is None:
        raise SystemExit(f'cannot locate core/AcdcUse.cc below {root}')
    if not any(path.is_relative_to(Path(p).resolve()) for p in ('/tmp', tempfile.gettempdir())):
        raise SystemExit(f'refusing non-temporary source tree: {path}')
    raw = path.read_bytes()
    newline = '\r\n' if b'\r\n' in raw else '\n'
    src = raw.decode().replace('\r\n','\n')
    if 'C53 temporary validation observer:' in src:
        return
    target = 'void Solver::prepPrint() {'
    if src.count(target) != 1 or src.count('#include <cinttypes>') != 1:
        raise SystemExit('unexpected source structure; no changes made')
    src = src.replace('#include <cinttypes>', '#include <cinttypes>\n#include <cstdlib>', 1)
    path.write_bytes(src.replace(target, target+BODY, 1).replace('\n', newline).encode())

if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('source', nargs='+')
    for source in ap.parse_args().source:
        apply(source)
