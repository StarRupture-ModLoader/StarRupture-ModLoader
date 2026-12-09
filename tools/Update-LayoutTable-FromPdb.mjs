#!/usr/bin/env node
// Builds a server layout table (core/layout_table_server_<CL>.generated.h) for a
// game build from that build's own PDB, starting from an older table of the same
// format. Tools/Update-LayoutTable.ps1 builds a table from a Game-SDK dump; this
// is for a build that has a server exe and PDB but no SDK dump yet.
//
//   node tools/Update-LayoutTable-FromPdb.mjs keys <old.h> --lib <layout-table.mjs> [--out keys.txt]
//   node tools/Update-LayoutTable-FromPdb.mjs gen <old.h> <layout.json> --lib <layout-table.mjs> --cl <build>
//        --namespace <name> [--per-build keys.txt] [--out new.h] [--report-json report.json]
//   node tools/Update-LayoutTable-FromPdb.mjs roundtrip <old.h> --lib <layout-table.mjs>
//
// Inputs
//   <old.h>        the newest table of the same format (offsets, sizes, masks, kind, path,
//                  alignment, consumer tags). Names, kinds, paths, alignments and consumer
//                  tags come from it; only offsets, sizes and masks can change.
//   <layout.json>  `sr-aobscan <game.exe> --layout <keys.txt> --json` for the new build, with
//                  the keys the `keys` command wrote. A key the PDB says the class no longer
//                  has (NOMEMBER) drops its row and is printed. Any other key the PDB cannot
//                  resolve keeps its old row (a UFunction parameter block of an engine
//                  library, for one). A key the file has no answer for is an error.
//   --lib          ci/layout-table.mjs of starrupture-ci (parseHeader, parseLayoutReport,
//                  renderHeader). parseLayoutReport is on the starrupture-ci branch
//                  ci/server-layout-keys; starrupture-ci main does not have it yet.
//   --per-build    keys (`Class::Member`, or `Class` for its size) the loader resolves per
//                  build, by the version map or the per-build field list, rather than by the
//                  offset compiled in.
//
// Rule for a class that moved
//   The table records what the compiled code believes, so it must not hide a moved class
//   the compiled code reads at the old offsets:
//     - a class no `core` or `plugin-sdk` consumer reads (tag `keys` only, or none) takes
//       the PDB values;
//     - a class a `core` or `plugin-sdk` consumer reads takes the PDB values only when every
//       changed key of it is in --per-build; otherwise the whole class keeps its old values.
//   A class that keeps its old values (FTransform, for one) keeps what the compiled consumers
//   believe. When that is also what the game's reflection reports, as for FTransform at 24,
//   the runtime check finds no change; when it is not, the check reports the class.
//   A class that did not move is written as it was. The output is deterministic.
//
// gen writes the marker line `// layout-table-source: game PDB ...` as the header's second line.
// roundtrip feeds the old table's own values back as a report and checks the written header
// equals the old one byte for byte (the marker line aside).

import { readFileSync, writeFileSync } from 'node:fs';
import { pathToFileURL } from 'node:url';
import { resolve } from 'node:path';

const cmp = (a, b) => (a < b ? -1 : a > b ? 1 : 0);
const KIND_BLUEPRINT = 4;
const HARD = ['core', 'plugin-sdk'];

function parseArgs(argv, valued) {
  const opt = {};
  const pos = [];
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (a.startsWith('--')) {
      const k = a.slice(2);
      if (!valued.includes(k)) throw new Error(`unknown option ${a}`);
      if (i + 1 >= argv.length) throw new Error(`${a} needs a value`);
      opt[k] = argv[++i];
    } else pos.push(a);
  }
  return { opt, pos };
}

async function loadLib(path) {
  if (!path) throw new Error('--lib <layout-table.mjs> is required');
  return import(pathToFileURL(resolve(path)).href);
}

function readTable(lib, path) {
  const text = readFileSync(path, 'utf8');
  const table = lib.parseHeader(text, path);
  table.granularity = Number(/kGranularity = (\d+);/.exec(text)?.[1] ?? 0);
  return { table, text };
}

// Every class that has a size, and every row, as aobscan layout keys. A UClass has no size
// (0): its members are the keys. A Blueprint class is an asset, not a C++ type: no key.
function keyLines(table) {
  const lines = [];
  for (const c of table.classes) {
    if (c.kind === KIND_BLUEPRINT) continue;
    lines.push(`# ${c.name}`);
    if (c.sizeOf) lines.push(c.name);
    for (const r of c.rows) lines.push(`${c.name}::${r.member}`);
  }
  return lines.filter((l, i, a) => !(l.startsWith('# ') && (i + 1 === a.length || a[i + 1].startsWith('# '))));
}

function plainKeys(table) {
  return keyLines(table).filter((l) => !l.startsWith('#'));
}

function rowOrder(a, b) {
  return a.offset - b.offset || cmp(a.member, b.member);
}

// Returns { table, decisions, unresolved, dropped, noKey }.
function build(old, report, cl, perBuild) {
  const byKey = new Map(report.map((k) => [k.key, k]));
  const decisions = [];
  const unresolved = [];
  const dropped = [];
  const noKey = [];
  const ok = (k) => k && k.result === 'OK';
  const classes = old.classes.map((c) => {
    const changes = [];
    const next = { ...c, rows: c.rows.map((r) => ({ ...r })) };
    if (c.kind !== KIND_BLUEPRINT) {
      if (c.sizeOf) {
        const k = byKey.get(c.name);
        if (!k) noKey.push(c.name);
        else if (!ok(k)) unresolved.push({ key: c.name, result: k.result, kind: c.kind, old: `sizeof ${c.sizeOf}` });
        else if (k.size !== c.sizeOf) {
          changes.push({ key: c.name, what: 'sizeof', old: c.sizeOf, new: k.size });
          next.sizeOf = k.size;
        }
      }
      const gone = new Set();
      next.rows.forEach((r, i) => {
        const key = `${c.name}::${r.member}`;
        const k = byKey.get(key);
        if (!k) {
          noKey.push(key);
          return;
        }
        if (k.result === 'NOMEMBER') {
          dropped.push({ key, kind: c.kind, old: `${r.offset}/${r.size}/${r.mask}` });
          gone.add(r.member);
          return;
        }
        if (!ok(k)) {
          unresolved.push({ key, result: k.result, kind: c.kind, old: `${r.offset}/${r.size}/${r.mask}` });
          return;
        }
        const offset = k.offset ?? r.offset;
        const size = r.size === 0 ? 0 : k.size; // an old size of 0 is "not compared": leave it
        const mask = k.boolMask ?? 0;
        if (offset !== r.offset || size !== r.size || mask !== r.mask) {
          changes.push({ key, what: 'row', old: { offset: r.offset, size: r.size, mask: r.mask }, new: { offset, size, mask } });
          next.rows[i] = { member: r.member, offset, size, mask };
        }
      });
      next.rows = next.rows.filter((r) => !gone.has(r.member));
    }
    const bits = c.consumers ?? [];
    const hard = bits.some((b) => HARD.includes(b));
    let decision = 'unchanged';
    let reason = 'the PDB agrees with the old table';
    let out = next;
    if (changes.length) {
      const notPerBuild = changes.filter((x) => !perBuild.has(x.key));
      if (!hard) {
        decision = 'pdb';
        reason = bits.length ? 'read by keys only; the version map resolves it per build' : 'no consumer tag';
      } else if (notPerBuild.length === 0) {
        decision = 'pdb';
        reason = 'every changed key is resolved per build';
      } else {
        decision = 'kept-old';
        reason = `read by ${bits.join('+')} at compiled offsets; not per build: ${notPerBuild.map((x) => x.key).join(', ')}`;
        out = { ...c, rows: c.rows.filter((r) => !dropped.some((d) => d.key === `${c.name}::${r.member}`)).map((r) => ({ ...r })) };
      }
    }
    if (decision !== 'unchanged' || changes.length) decisions.push({ name: c.name, kind: c.kind, consumers: bits, decision, reason, changes });
    out.rows.sort(rowOrder);
    return out;
  });
  return { table: { ...old, cl, classes }, decisions, unresolved, dropped, noKey };
}

function render(lib, table, namespace) {
  return lib.renderHeader({ ...table, tagged: table.tagged ?? true }, { namespace });
}

// A table made here says so on its second line, so CI can tell it from one made
// from an SDK (tools/Update-LayoutTable.ps1) and not regenerate it from the SDK.
const MARKER = '// layout-table-source: game PDB (tools/Update-LayoutTable-FromPdb.mjs), not the SDK';

function withMarker(text) {
  const lines = text.split('\n');
  lines.splice(1, 0, MARKER);
  return lines.join('\n');
}

function withoutMarker(text) {
  return text.split('\n').filter((l) => l !== MARKER).join('\n');
}

async function main(argv) {
  const [cmd, ...rest] = argv;
  if (cmd === 'keys') {
    const { opt, pos } = parseArgs(rest, ['lib', 'out']);
    if (pos.length !== 1) throw new Error('usage: keys <old.h> --lib <layout-table.mjs> [--out keys.txt]');
    const lib = await loadLib(opt.lib);
    const { table } = readTable(lib, pos[0]);
    const text = [
      '# Layout keys of a server table, for sr-aobscan --layout: a class name is its size, Class::Member is an offset, size and bool mask.',
      ...keyLines(table),
    ].join('\n') + '\n';
    if (opt.out) writeFileSync(opt.out, text);
    else process.stdout.write(text);
    process.stderr.write(`keys: ${plainKeys(table).length}\n`);
  } else if (cmd === 'gen') {
    const { opt, pos } = parseArgs(rest, ['lib', 'cl', 'namespace', 'per-build', 'out', 'report-json']);
    if (pos.length !== 2 || !opt.cl || !opt.namespace) throw new Error('usage: gen <old.h> <layout.json> --lib <layout-table.mjs> --cl <build> --namespace <name> [--per-build keys.txt] [--out new.h] [--report-json f]');
    const lib = await loadLib(opt.lib);
    const { table: old } = readTable(lib, pos[0]);
    const report = lib.parseLayoutReport(readFileSync(pos[1], 'utf8'), pos[1]);
    const perBuild = new Set(opt['per-build'] ? readFileSync(opt['per-build'], 'utf8').split(/\r?\n/).map((l) => l.trim()).filter((l) => l && !l.startsWith('#')) : []);
    const { table, decisions, unresolved, dropped, noKey } = build(old, report, Number(opt.cl), perBuild);
    if (noKey.length) throw new Error(`the layout file has no answer for ${noKey.length} keys: ${noKey.join(', ')}`);
    const text = withMarker(render(lib, table, opt.namespace));
    if (opt.out) writeFileSync(opt.out, text);
    else process.stdout.write(text);
    if (opt['report-json']) writeFileSync(opt['report-json'], JSON.stringify({ cl: Number(opt.cl), decisions, unresolved, dropped }, null, 2) + '\n');
    const rows = table.classes.reduce((s, c) => s + c.rows.length, 0);
    process.stderr.write(`gen: ${table.classes.length} classes, ${rows} rows; ${decisions.length} classes moved, ${decisions.filter((d) => d.decision === 'kept-old').length} kept at the old values; ${unresolved.length} keys unresolved, ${dropped.length} rows dropped\n`);
    for (const d of dropped) process.stderr.write(`gen: dropped ${d.key} (the build no longer has it; was ${d.old})\n`);
  } else if (cmd === 'roundtrip') {
    const { opt, pos } = parseArgs(rest, ['lib']);
    if (pos.length !== 1) throw new Error('usage: roundtrip <old.h> --lib <layout-table.mjs>');
    const lib = await loadLib(opt.lib);
    const { table, text } = readTable(lib, pos[0]);
    const ns = /^namespace (\w+) \{/m.exec(text)?.[1];
    const report = [];
    for (const c of table.classes) {
      if (c.kind === KIND_BLUEPRINT) continue;
      if (c.sizeOf) report.push({ key: c.name, result: 'OK', size: c.sizeOf });
      for (const r of c.rows) report.push({ key: `${c.name}::${r.member}`, result: 'OK', offset: r.offset, size: r.size, boolMask: r.mask });
    }
    const out = render(lib, build(table, report, table.cl, new Set()).table, ns);
    const same = out === withoutMarker(text.replace(/\r\n/g, '\n'));
    process.stdout.write(same ? `roundtrip: identical (${out.length} bytes)\n` : 'roundtrip: DIFFERENT\n');
    if (!same) process.exitCode = 3;
  } else {
    throw new Error('usage: keys|gen|roundtrip ...');
  }
}

main(process.argv.slice(2)).catch((e) => {
  process.stderr.write(`update-layout-table-from-pdb: ${e.message}\n`);
  process.exitCode = 2;
});
