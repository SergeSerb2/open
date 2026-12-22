// Counts calls and tokens for everyday tasks: open-agent over MCP, an older
// open-agent over its command line, and Playwright MCP. All of them use the
// same browser and the same local pages. Every task checks its answer.
//
//   npm install --prefix /tmp/mcp @modelcontextprotocol/sdk @playwright/mcp js-tiktoken
//   node Desktop/tests/e2e/agent_measure.mjs CLI OLD_CLI CHROME /tmp/mcp
//
// Tokens are o200k tokens of the arguments and the results. Other models count
// differently, but the order of size is the same. The tasks are fixed scripts,
// so they show the best case for each tool, not what a model would choose.
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {mkdtempSync, readFileSync, rmSync} from 'node:fs';
import {createServer} from 'node:http';
import {createRequire} from 'node:module';
import {tmpdir} from 'node:os';
import {join, resolve} from 'node:path';
import {createInterface} from 'node:readline';

const [cli, oldCli, chrome, npm] = process.argv.slice(2).map(p => resolve(p));
const load = createRequire(join(npm, 'package.json'));
const {Client} = load('@modelcontextprotocol/sdk/client/index.js');
const {StdioClientTransport} = load('@modelcontextprotocol/sdk/client/stdio.js');
const encoder = load('js-tiktoken').getEncoding('o200k_base');
const size = text => encoder.encode(text).length;

const menu = `<nav>${Array.from({length: 30}, (_, i) => `<a href="/s${i}">Section ${i}</a> `).join('')}</nav>`;
const words = 'the river carries sand and light past old stone towns where people still mend nets by hand'.split(' ');
const prose = seed => Array.from({length: 45}, (_, i) => words[(i * 7 + seed * 5 + i * seed) % words.length]).join(' ');
const pages = {
  '/article': `<title>Rivers</title>${menu}<h1>Rivers</h1>` + Array.from({length: 50}, (_, i) =>
      `<p>${prose(i)}.${i === 30 ? ' The bridge opened in 1874.' : ''}</p>`).join(''),
  '/search': `<title>Docs</title>${menu}<label>Search <input id=q></label><button onclick="go()">Go</button><ul id=r></ul>
    <script>const go = () => r.innerHTML = Array.from({length: 15}, (_, i) =>
        '<li><a href="/d'+i+'">'+q.value+' guide '+i+'</a><p>How to use '+q.value+', part '+i+'.</p>').join('');
    q.onkeydown = e => { if (e.key === 'Enter') go(); };</script>`,
  '/shop': `<title>Shop</title>${menu}<p id=cart>Cart: 0 items</p><ul>` + Array.from({length: 40}, (_, i) =>
      `<li><h3>${i === 27 ? 'Copper kettle' : 'Product ' + i}</h3><p>${prose(i).slice(0, 90)}</p>
       <button onclick="cart.textContent='Cart: 1 item, '+this.closest('li').querySelector('h3').textContent">Add to cart</button>`).join('') + '</ul>',
  '/form': `<title>Contact</title>${menu}<label>Name <input id=n></label><label>Email <input id=e></label>
    <label>Country <select id=c><option>Canada<option>France<option>Japan</select></label>
    <label><input type=checkbox id=k> Keep me posted</label><label>Note <textarea id=t></textarea></label>
    <button onclick="o.textContent=[n.value,e.value,c.value,k.checked,t.value].join('/')">Check</button><p id=o></p>`,
  '/build': `<title>Build</title>${menu}<p id=s>Build running</p><pre>${Array.from({length: 60}, (_, i) => `step ${i} ok`).join('\n')}</pre>
    <script>setTimeout(() => s.textContent = 'Build passed in 42 s', 1500)</script>`,
};
const server = createServer((req, res) => res.writeHead(200, {'Content-Type': 'text/html; charset=utf-8'})
    .end(pages[req.url] ?? '')).listen(0, '127.0.0.1');
await new Promise(done => server.once('listening', done));
const at = path => `http://127.0.0.1:${server.address().port}${path}`;
const tmp = mkdtempSync(join(tmpdir(), 'agent-measure-'));

// One tool under test. `call` returns the text that a model would get.
class Meter {
  calls = 0;
  tokens = 0;
  count(input, output) {
    this.calls++;
    this.tokens += size(input) + size(output);
    return output;
  }
}
class Mcp extends Meter {
  async start(command, args) {
    this.client = new Client({name: 'measure', version: '1'});
    await this.client.connect(new StdioClientTransport({command, args, cwd: tmp, stderr: 'ignore'}));
    this.setup = size(JSON.stringify((await this.client.listTools()).tools)) + size(this.client.getInstructions() ?? '');
    return this;
  }
  async call(name, args = {}) {
    const result = await this.client.callTool({name, arguments: args});
    const text = result.content.map(part => part.text ?? '').join('\n');
    assert(!result.isError, `${name}: ${text}`);
    return this.count(name + JSON.stringify(args), text);
  }
  // Playwright MCP can answer with the name of a file. Reading it is a call.
  async page(name, args) {
    const text = await this.call(name, args);
    const file = text.match(/\[Snapshot\]\((.+?)\)/)?.[1];
    return file ? this.count('Read' + file, readFileSync(join(tmp, file), 'utf8')) : text;
  }
  stop() { return this.client.close(); }
}
class Lines extends Meter {
  async start(command) {
    this.child = spawn(command, ['--isolated', 'run'], {stdio: ['pipe', 'pipe', 'ignore']});
    this.lines = createInterface({input: this.child.stdout})[Symbol.asyncIterator]();
    this.setup = size((await import('node:child_process')).execFileSync(command, ['--help'], {encoding: 'utf8'}));
    return this;
  }
  async call(...command) {
    const line = JSON.stringify(command);
    this.child.stdin.write(line + '\n');
    const {value} = await this.lines.next();
    assert(value && !value.includes('"error"'), `${line}: ${value}`);
    return this.count(line, value);
  }
  async stop() {
    this.child.stdin.end();
    await new Promise(done => this.child.once('close', done));
  }
}
const ref = (text, name) => {
  const line = text.split('\n').find(l => l.includes(name));
  assert(line, name);
  return line.match(/@\w+|(?<=ref=)\w+/)[0];
};
const oldRef = (text, name) => JSON.parse(text).controls.find(c => c.name.includes(name)).ref;

const tasks = {
  'Find a fact in a long article': {
    expect: '1874',
    async open(t) {
      let text = await t.call('open', {url: at('/article'), then: 'read'});
      for (let after = 4000; !text.includes('1874'); after += 4000) {
        text = await t.call('read', {after: Number(text.match(/after[^\d]*(\d+)/)?.[1] ?? after)});
      }
      return text;
    },
    async old(t) {
      await t.call('open', at('/article'));
      let text = await t.call('read');
      while (!text.includes('1874')) {
        text = await t.call('read', String(JSON.parse(text).next));
      }
      return text;
    },
    playwright: t => t.page('browser_navigate', {url: at('/article')}),
  },
  'Search and read the results': {
    expect: 'mojo guide 14',
    async open(t) {
      const text = await t.call('open', {url: at('/search'), then: 'snapshot'});
      return t.call('type', {ref: ref(text, 'Search'), text: 'mojo', key: 'Enter', then: 'read'});
    },
    async old(t) {
      await t.call('open', at('/search'));
      const text = await t.call('snapshot');
      await t.call('fill', oldRef(text, 'Search'), 'mojo');
      await t.call('click', oldRef(text, 'Go'));
      await t.call('wait', 'guide 14');
      return t.call('read');
    },
    async playwright(t) {
      const text = await t.page('browser_navigate', {url: at('/search')});
      return t.page('browser_type', {target: ref(text, 'textbox'), text: 'mojo', submit: true});
    },
  },
  'Put one of 40 products in the cart': {
    expect: 'Cart: 1 item, Copper kettle',
    async open(t) {
      await t.call('open', {url: at('/shop')});
      const text = await t.call('snapshot', {find: 'kettle'});
      return t.call('click', {ref: ref(text, 'Add to cart'), then: 'read'});
    },
    // The older tool gives no name to tell 40 equal buttons apart, so the
    // agent has to count them.
    async old(t) {
      await t.call('open', at('/shop'));
      await t.call('read');
      const text = await t.call('snapshot');
      const buttons = JSON.parse(text).controls.filter(c => c.name === 'Add to cart');
      await t.call('click', buttons[27].ref);
      return t.call('read');
    },
    async playwright(t) {
      const text = await t.page('browser_navigate', {url: at('/shop')});
      return t.page('browser_click', {target: ref(text.slice(text.indexOf('Copper kettle')), 'Add to cart')});
    },
  },
  'Fill a form with five fields': {
    expect: 'Ada/ada@example.org/Japan/true/Hello',
    async open(t) {
      const text = await t.call('open', {url: at('/form'), then: 'snapshot'});
      await t.call('type', {ref: ref(text, 'Name'), text: 'Ada'});
      await t.call('type', {ref: ref(text, 'Email'), text: 'ada@example.org'});
      await t.call('select', {ref: ref(text, 'Country'), options: ['Japan']});
      await t.call('click', {ref: ref(text, 'Keep me')});
      await t.call('type', {ref: ref(text, 'Note'), text: 'Hello'});
      return t.call('click', {ref: ref(text, 'Check'), then: 'read'});
    },
    old: null,  // It cannot choose from a list.
    async playwright(t) {
      const text = await t.page('browser_navigate', {url: at('/form')});
      const field = (name, type, value) => ({target: ref(text, name), name, type, value});
      await t.call('browser_fill_form', {fields: [
        field('textbox "Name', 'textbox', 'Ada'), field('textbox "Email', 'textbox', 'ada@example.org'),
        field('combobox', 'combobox', 'Japan'), field('checkbox', 'checkbox', 'true'),
        field('textbox "Note', 'textbox', 'Hello')]});
      return t.page('browser_click', {target: ref(text, 'button "Check')});
    },
  },
  'Wait for a build and read the result': {
    expect: 'Build passed in 42 s',
    async open(t) {
      await t.call('open', {url: at('/build'), then: 'read'});
      return t.call('wait', {text: 'passed', then: 'read'});
    },
    async old(t) {
      await t.call('open', at('/build'));
      await t.call('read');
      await t.call('wait', 'passed');
      return t.call('changes');
    },
    async playwright(t) {
      await t.page('browser_navigate', {url: at('/build')});
      await t.call('browser_wait_for', {text: 'passed'});
      return t.page('browser_snapshot', {});
    },
  },
};

const subjects = {
  open: () => new Mcp().start(cli, ['--isolated', 'mcp']),
  old: () => new Lines().start(oldCli),
  playwright: () => new Mcp().start('node', [join(npm, 'node_modules/@playwright/mcp/cli.js'), '--headless',
    '--isolated', '--no-sandbox', '--executable-path', chrome, '--output-dir', join(tmp, '.playwright-mcp')]),
};
const table = {};
await Promise.all(Object.entries(subjects).map(async ([name, start]) => {
  table[name] = {};
  for (const [task, {expect, [name]: run}] of Object.entries(tasks)) {
    if (!run) {
      table[name][task] = 'cannot';
      continue;
    }
    const meter = await start();
    const answer = await run(meter);
    assert(answer.includes(expect), `${name}, ${task}: ${answer.slice(0, 500)}`);
    table[name].setup = meter.setup;
    table[name][task] = `${meter.calls} calls, ${meter.tokens} tokens`;
    await meter.stop();
  }
}));
console.log(JSON.stringify(table, null, 2));
server.close();
server.closeAllConnections();
rmSync(tmp, {recursive: true, force: true});
