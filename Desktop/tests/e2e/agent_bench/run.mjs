// Lets a real model do the tasks of tasks.mjs through MCP and counts what the
// whole run costs: tool list, calls, results, and the history that every turn
// sends again.
//
//   npm install --prefix /tmp/mcp @playwright/mcp
//   node Desktop/tests/e2e/agent_bench/run.mjs --npm /tmp/mcp --chrome CHROME \
//       --subject new=out/Open/open-agent --subject playwright \
//       --tasks dev --model claude-haiku-5-5 --repeat 2 --out results.jsonl
//   node Desktop/tests/e2e/agent_bench/run.mjs --report results.jsonl
//
// --tasks takes dev, unseen, all or names. Every run has its own pages, its
// own browser and an empty directory. It needs a signed-in `claude`.
import {execFileSync, spawn} from 'node:child_process';
import {appendFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join, resolve} from 'node:path';
import {parseArgs} from 'node:util';
import {serve} from './pages.mjs';
import {judge, tasks} from './tasks.mjs';

const {values: o} = parseArgs({options: {
  npm: {type: 'string'}, chrome: {type: 'string'}, subject: {type: 'string', multiple: true}, tasks: {type: 'string', default: 'dev'},
  model: {type: 'string', default: 'claude-haiku-5-5'}, effort: {type: 'string', default: 'low'}, repeat: {type: 'string', default: '1'},
  jobs: {type: 'string', default: '5'}, out: {type: 'string', default: 'results.jsonl'}, label: {type: 'string', default: ''}, report: {type: 'string', multiple: true}}});

const system = `You do tasks in a web browser with the browser tools. Work without questions. When you are done, reply with the answer in one or two sentences.`;

const parse = text => text.trim().split('\n').flatMap(line => { try { return [JSON.parse(line)]; } catch { return []; } });

async function run(subject, name, round) {
  const [label, path] = subject.split('=');
  const task = tasks[name];
  const site = await serve();
  const dir = mkdtempSync(join(tmpdir(), 'agent-bench-'));
  const server = path ? {command: resolve(path), args: ['--isolated', 'mcp']} : {command: 'node', args: [
    join(resolve(o.npm), 'node_modules/@playwright/mcp/cli.js'), '--headless', '--isolated', '--no-sandbox', '--executable-path', resolve(o.chrome), '--output-dir', join(dir, 'out')]};
  writeFileSync(join(dir, 'mcp.json'), JSON.stringify({mcpServers: {browser: {...server, env: {TMPDIR: dir}}}}));
  const child = spawn('claude', ['-p', '--model', o.model, '--effort', o.effort, '--strict-mcp-config', '--mcp-config', 'mcp.json', '--tools', '',
    '--setting-sources', '', '--system-prompt', system, '--allowedTools', 'mcp__browser', '--no-session-persistence', '--output-format', 'stream-json', '--verbose',
    `Open ${site.origin}${task.path} in the browser. ${task.ask}`],
  {cwd: dir, stdio: ['ignore', 'pipe', 'pipe'], env: {...process.env, ENABLE_TOOL_SEARCH: 'false', MAX_MCP_OUTPUT_TOKENS: '100000'}});
  let text = '', errors = '';
  child.stdout.on('data', d => text += d);
  child.stderr.on('data', d => errors += d);
  const started = Date.now();
  let slow = false;
  const limit = setTimeout(() => { slow = true; child.kill(); }, 240_000);
  await new Promise(done => child.once('close', done));
  clearTimeout(limit);
  const lines = parse(text), end = lines.find(l => l.type === 'result'), init = lines.find(l => l.subtype === 'init');
  // One reply of the model arrives in several lines with the same id.
  const requests = new Map(lines.filter(l => l.type === 'assistant').map(l => [l.message.id, l.message.usage]));
  const calls = lines.filter(l => l.type === 'assistant').flatMap(l => l.message.content.filter(c => c.type === 'tool_use').map(c => c.name.replace('mcp__browser__', '')));
  const u = end?.usage ?? {};
  const input = (u.input_tokens ?? 0) + (u.cache_creation_input_tokens ?? 0) + (u.cache_read_input_tokens ?? 0);
  const summed = [...requests.values()].reduce((n, v) => n + v.input_tokens + v.cache_creation_input_tokens + v.cache_read_input_tokens, 0);
  const problem = !init?.tools.length || !init.model.startsWith(o.model) ? 'harness: no tools or another model' :
    slow ? 'over four minutes' : !end || end.is_error && end.api_error_status ? 'harness: ' + (end?.result ?? errors).slice(0, 200) : judge(task, end.result, site.log);
  const row = {subject: label, task: name, group: task.group, unseen: !!task.unseen, model: o.model, effort: o.effort, round, label: o.label, problem, turns: requests.size, calls,
    total: input + (u.output_tokens ?? 0), input, output: u.output_tokens ?? 0, first: Math.max(0, ...[...requests.values()].slice(0, 1).map(v => v.input_tokens + v.cache_creation_input_tokens + v.cache_read_input_tokens)),
    usd: end?.total_cost_usd ?? 0, seconds: Math.round((Date.now() - started) / 100) / 10, mismatch: summed !== input, answer: (end?.result ?? '').slice(0, 400), when: new Date().toISOString()};
  appendFileSync(o.out, JSON.stringify(row) + '\n');
  const keep = join(dirname(resolve(o.out)), 'transcripts');
  mkdirSync(keep, {recursive: true});
  writeFileSync(join(keep, [o.label || 'run', label, name, o.model, round, Date.now()].join('.') + '.jsonl'), text);
  site.close();
  rmSync(dir, {recursive: true, force: true, maxRetries: 5});
  console.log(`${row.problem ? 'FAIL' : 'ok  '} ${label.padEnd(11)} ${name.padEnd(10)} ${String(row.turns).padStart(2)} turns ${String(row.total).padStart(7)} tokens ${row.problem}`);
}

const mean = list => list.reduce((a, b) => a + b, 0) / list.length;
const spread = list => Math.sqrt(list.reduce((a, b) => a + (b - mean(list)) ** 2, 0) / Math.max(1, list.length - 1));

// Runs that the service broke do not count for or against a tool.
export function report(rows) {
  for (const r of rows.filter(r => r.problem.startsWith('harness'))) console.log(`Not counted: ${r.subject} ${r.task} round ${r.round}: ${r.problem}`);
  rows = rows.filter(r => !r.problem.startsWith('harness'));
  const subjects = [...new Set(rows.map(r => r.subject))];
  const show = (title, key) => {
    console.log(`\n| ${title} | ${subjects.map(s => `${s}: success | turns | tokens`).join(' | ')} |\n|${' --- |'.repeat(1 + subjects.length * 3)}`);
    for (const k of new Set(rows.map(key))) {
      console.log(`| ${k} | ` + subjects.map(s => {
        const some = rows.filter(r => r.subject === s && key(r) === k);
        return some.length ? `${some.filter(r => !r.problem).length}/${some.length} | ${mean(some.map(r => r.turns)).toFixed(1)} | ${Math.round(mean(some.map(r => r.total)))} ±${Math.round(spread(some.map(r => r.total)))}` : '– | – | –';
      }).join(' | ') + ' |');
    }
  };
  show('Task', r => r.task);
  show('Group', r => r.group);
  show('Set', r => r.unseen ? 'Unseen tasks' : 'Development tasks');
  show('All', () => 'All');
  for (const s of subjects) {
    const some = rows.filter(r => r.subject === s);
    console.log(`${s}: ${some.length} runs, first request ${Math.round(mean(some.map(r => r.first)))} tokens, output ${Math.round(mean(some.map(r => r.output)))}, $${mean(some.map(r => r.usd)).toFixed(4)} a run, ${mean(some.map(r => r.seconds)).toFixed(1)} s`);
  }
}

if (o.report) {
  report(o.report.flatMap(f => parse(readFileSync(f, 'utf8'))));
} else {
  execFileSync('claude', ['--version']);
  if (o.chrome && !existsSync(o.chrome)) throw new Error('No browser at ' + o.chrome);
  const names = Object.keys(tasks).filter(n => o.tasks === 'all' || (o.tasks === 'dev' && !tasks[n].unseen) || (o.tasks === 'unseen' && tasks[n].unseen) || o.tasks.split(',').includes(n));
  // The subjects take turns, so that a busy machine slows all of them alike.
  const queue = Array.from({length: Number(o.repeat)}, (_, i) => names.flatMap(n => o.subject.map(s => [s, n, i]))).flat();
  await Promise.all(Array.from({length: Number(o.jobs)}, async () => { while (queue.length) await run(...queue.shift()); }));
}
