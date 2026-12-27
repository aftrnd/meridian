// Game reports: one issue per game.
//
// A player files a report with one of the three forms in .github/ISSUE_TEMPLATE. This script
// reads the game's Steam number from the report, finds that game's one issue (or opens it, named
// as Steam names the game), copies the report there as a comment and closes the report. It then
// counts the game's reports and writes the list of every game to community.json on the
// compat-data branch.
//
// Meridian has two engines, and a game can run well on one and not on the other. So a game's
// issue keeps the results of each apart, told by the engine version in the report: 4 is the
// legacy engine, 5 and later the Meridian Engine. The newer engine is what a game is shown as
// (its label, and the counts outside "engines" in the list); the legacy engine's results stand
// in for it until somebody has reported the game on the newer one.
//
// A report filed by the account this repository belongs to is Meridian's developer's own test of
// the game. It counts as any player's does, and the list also carries it by itself ("tested"),
// so a game that test says runs well can be shown as Meridian Verified without a hand in it.
//
// What a person does by hand:
//   - Close a game's issue when there is nothing left to fix. A later report of a problem opens
//     it again. Rename it when Steam's name for the game is wrong.
//   - Comment "/fixed 0.23.0" (or "/fixed engine 4.4.2") on a game's issue when a fix ships.
//     Reports from older versions stop counting, and a problem reported from that version or a
//     later one opens the issue again, marked as a regression. Deleting the comment takes it back.
//     An engine's version is a fix for that engine alone ("/fixed engine 5.0.1" says nothing of
//     the legacy engine), and the issue stays open while the other one has a problem to fix.
//
// Everything is worked out again from the issues on every run, so a run that is skipped, or
// stopped half way, loses nothing: the next one picks it up.

import { readFile } from 'node:fs/promises';
import { pathToFileURL } from 'node:url';

export const RESULTS = {
  well: { label: 'runs well', words: 'Runs well', key: 'runsWell', template: '1-runs-well.yml' },
  issues: { label: 'runs with issues', words: 'Runs with issues', key: 'runsWithIssues', template: '2-runs-with-issues.yml' },
  nostart: { label: 'does not start', words: "Doesn't start", key: 'doesNotStart', template: '3-does-not-start.yml' },
};

/** The two engines, the one a game is shown by first. */
export const ENGINES = {
  meridian: { heading: 'Meridian Engine', words: 'Meridian Engine' },
  legacy: { heading: 'Legacy engine', words: 'legacy engine' },
};

/** Which engine a version is of. The legacy engine is version 4 and stays that. */
export const engineOf = (version) => (Number.parseInt(version, 10) >= 5 ? 'meridian' : 'legacy');

export const LABEL = { report: 'report', game: 'game', needsInfo: 'needs info', regression: 'regression', legacy: 'legacy engine' };

/** Every label this script uses. A form's labels are only applied when they exist. */
export const LABELS = [
  { name: LABEL.report, color: 'c5def5', description: "A player's report. A script files it under its game." },
  { name: LABEL.game, color: '1d76db', description: 'One per game: how it runs for players.' },
  { name: RESULTS.well.label, color: '2da44e', description: 'Players report that it runs well.' },
  { name: RESULTS.issues.label, color: 'd4a72c', description: 'Players report issues while playing.' },
  { name: RESULTS.nostart.label, color: 'cf222e', description: "Players report that it doesn't start." },
  { name: LABEL.regression, color: 'b60205', description: 'Reported again after a fix.' },
  { name: LABEL.legacy, color: 'bfc5cc', description: 'Only the legacy engine has a problem reported.' },
  { name: LABEL.needsInfo, color: 'fbca04', description: 'Waiting for the reporter.' },
];

export const DATA_BRANCH = 'compat-data';
export const DATA_PATH = 'community.json';
const STORE_HEADING = 'Steam store link';
// The engine was called Wine Engine before Meridian 0.27, and reports filed then keep that heading.
const ANSWERS = { 'Steam store link': 'store', 'Meridian version': 'meridian', 'Meridian Engine version': 'engine', 'Wine Engine version': 'engine', 'Mac and macOS': 'mac' };
const DETAILS_HEADINGS = new Set(['Anything worth knowing', 'What goes wrong', 'What happens']);
const OWNERS = new Set(['OWNER', 'MEMBER', 'COLLABORATOR']);
const MONTHS = ['January', 'February', 'March', 'April', 'May', 'June', 'July', 'August', 'September', 'October', 'November', 'December'];

// MARK: - Reading a report

/** The form's answers by heading. GitHub writes each one as "### Heading", a blank line, the answer. */
export function sections(body) {
  const parts = String(body ?? '').replace(/\r\n?/g, '\n').split(/^### +(.+)$/m);
  const out = { store: '', details: '', meridian: '', engine: '', mac: '' };
  let last = null;
  for (let i = 1; i < parts.length; i += 2) {
    const heading = parts[i].trim();
    const text = parts[i + 1].trim() === '_No response_' ? '' : parts[i + 1].trim();
    if (ANSWERS[heading]) last = ANSWERS[heading];
    else if (DETAILS_HEADINGS.has(heading)) last = 'details';
    else if (heading === 'Before you submit') last = null;
    else {
      // A heading the reporter wrote inside an answer stays part of that answer.
      if (last === 'details') out.details += `\n\n### ${heading}\n\n${text}`;
      continue;
    }
    if (last) out[last] = text;
  }
  return out;
}

/** The Steam number in a store link, or in an answer that is only the number. */
export function findAppId(store, body = '') {
  const link = /(?:store\.steampowered\.com|steamcommunity\.com)\/app\/(\d{1,10})\b/i;
  const bare = /^\s*(\d{1,10})\s*$/.exec(store);
  const found = link.exec(store) ?? bare ?? link.exec(body);
  const id = found ? Number(found[1]) : 0;
  return id > 0 ? id : null;
}

/** The version number in an answer ("0.22.0", "v0.22", "Meridian 0.22.0"), or null when it has none. */
export function readVersion(text) {
  return /(?:^|[^\d.])v?(\d+\.\d+(?:\.\d+)?)(?![\d.]*\d)/.exec(String(text ?? ''))?.[1] ?? null;
}

export function compareVersions(a, b) {
  const pa = String(a).split('.').map(Number);
  const pb = String(b).split('.').map(Number);
  for (let i = 0; i < Math.max(pa.length, pb.length); i += 1) {
    const d = (pa[i] || 0) - (pb[i] || 0);
    if (d !== 0) return d < 0 ? -1 : 1;
  }
  return 0;
}

/**
 * A reporter's words, made safe to repeat in this script's own comment: no hidden comment (the
 * counts are read from hidden comments this script writes), no mention that would notify a
 * stranger, and no more than `max` characters.
 */
export function clean(text, max) {
  return String(text ?? '')
    .replace(/\r\n?/g, '\n')
    .replace(/[\u0000-\u0008\u000b\u000c\u000e-\u001f\u200b-\u200f\u2028-\u202e]/g, '')
    .replace(/<!--/g, '&lt;!--')
    .replace(/-->/g, '--&gt;')
    .replace(/@(?=[A-Za-z0-9_-])/g, '@\u200b')
    .trim()
    .slice(0, max);
}

const oneLine = (text, max) => clean(text, max * 2).replace(/\s+/g, ' ').slice(0, max);

function resultOf(issue) {
  const names = new Set(issue.labels.map((l) => l.name));
  const hits = Object.keys(RESULTS).filter((k) => names.has(RESULTS[k].label));
  return hits.length === 1 ? hits[0] : null;
}

// MARK: - What this script writes into issues

/** JSON kept in a hidden comment. "<" and ">" are escaped so nothing in it can end the comment. */
const hidden = (kind, value) =>
  `<!-- ${kind} ${JSON.stringify(value).replace(/</g, '\\u003c').replace(/>/g, '\\u003e')} -->`;

/** A game's issue starts with its record. */
export function readGame(body) {
  const m = /^<!-- meridian-game (\{.*\}) -->/.exec(String(body ?? ''));
  if (!m) return null;
  try {
    const game = JSON.parse(m[1]);
    return Number.isInteger(game.appid) && game.appid > 0 ? game : null;
  } catch {
    return null;
  }
}

/** A filed report ends with its record. Only the last line counts, and the reporter's words are never last. */
export function readReport(body) {
  const m = /<!-- meridian-report (\{.*\}) -->\s*$/.exec(String(body ?? ''));
  if (!m) return null;
  try {
    const report = JSON.parse(m[1]);
    return RESULTS[report.result] && report.reporter && report.at ? report : null;
  } catch {
    return null;
  }
}

/** "/fixed 0.23.0" or "/fixed engine 4.4.2", on a line of its own. */
export function readFixed(body) {
  const m = /^\/fixed[ \t]+(engine[ \t]+)?v?(\d+\.\d+(?:\.\d+)?)[ \t]*$/im.exec(String(body ?? ''));
  return m ? { in: m[1] ? 'engine' : 'app', version: m[2] } : null;
}

const engineWords = (version) => `${ENGINES[engineOf(version)].words} ${version}`;
const fixedWords = (fixed) => (fixed.in === 'engine' ? engineWords(fixed.version) : `Meridian ${fixed.version}`);

/** Whether a fix is one for this engine: a version of Meridian is for both. */
const isFor = (fixed, engine) => fixed.in === 'app' || engineOf(fixed.version) === engine;

const longDate = (iso) => {
  const d = new Date(iso);
  return `${d.getUTCDate()} ${MONTHS[d.getUTCMonth()]} ${d.getUTCFullYear()}`;
};

const storeLink = (appid) => `https://store.steampowered.com/app/${appid}/`;

function reportLink(repo, result, game) {
  const query = new URLSearchParams({ template: RESULTS[result].template, title: game.name, store: storeLink(game.appid) });
  return `https://github.com/${repo}/issues/new?${query}`;
}

/** Whether a report is from the fixed version or a later one. With no fix, every report counts. */
function counts(report, fixed) {
  if (!fixed) return true;
  const version = fixed.in === 'engine' ? report.engine : report.app;
  return version != null && compareVersions(version, fixed.version) >= 0;
}

/**
 * One engine's reports: each player's latest, the ones that still count, and their totals.
 * `tested` is the one among them filed by `owner`, the account the repository belongs to: the
 * developer's own test.
 */
export function summarize(reports, fixed, owner = null) {
  const latest = new Map();
  for (const r of [...reports].sort((a, b) => Date.parse(a.at) - Date.parse(b.at))) latest.set(r.reporter, r);
  const current = [...latest.values()].filter((r) => counts(r, fixed));
  const totals = { well: 0, issues: 0, nostart: 0 };
  for (const r of current) totals[r.result] += 1;
  const brief = (r) => (r ? { result: r.result, app: r.app ?? null, engine: r.engine ?? null, at: r.at } : null);
  // GitHub's names differ in capitals only for show.
  const own = owner ? current.find((r) => String(r.reporter).toLowerCase() === owner.toLowerCase()) : null;
  return { current, totals, latest: brief(current.at(-1)), tested: brief(own) };
}

const problems = (totals) => totals.issues + totals.nostart;

/** The label a game wears: what most players report. Problems win a tie, and so does the worse one. */
export function tier(totals) {
  if (problems(totals) + totals.well === 0) return null;
  if (totals.well > problems(totals)) return 'well';
  return totals.nostart >= totals.issues ? 'nostart' : 'issues';
}

const NOTHING = { fixed: null, totals: { well: 0, issues: 0, nostart: 0 }, latest: null, tested: null };

/** What a game's record says of one engine. A game not counted yet has nothing. */
const on = (game, engine) => game.engines?.[engine] ?? NOTHING;

/** The engine a game is shown by: the newer one as soon as there is anything to say of it. */
function shownBy(game) {
  const { totals, fixed } = on(game, 'meridian');
  return totals.well + problems(totals) > 0 || fixed?.in === 'engine' ? 'meridian' : 'legacy';
}

export function gameBody(repo, game) {
  const engines = Object.keys(ENGINES);
  const results = Object.keys(RESULTS);
  const lines = [
    hidden('meridian-game', game),
    `How **${clean(game.name, 200)}** ([Steam](${storeLink(game.appid)})) runs in Meridian, from players' reports.`,
    '',
    `| | ${results.map((k) => RESULTS[k].words).join(' | ')} |`,
    '|---|---|---|---|',
    ...engines.map((e) => `| **${ENGINES[e].heading}** | ${results.map((k) => on(game, e).totals[k]).join(' | ')} |`),
    '',
  ];
  // A fix in Meridian itself is one for both engines, and is said once.
  for (const words of new Set(engines.flatMap((e) => (on(game, e).fixed ? [fixedWords(on(game, e).fixed)] : [])))) {
    lines.push(`**Fixed in ${words}.** Only reports from that version or a later one are counted.`, '');
  }
  const said = (r) => {
    const from = [r.app && `Meridian ${r.app}`, r.engine && engineWords(r.engine)].filter(Boolean).map((words) => `, ${words}`).join('');
    return `${RESULTS[r.result].words.toLowerCase()}${from}, ${longDate(r.at)}.`;
  };
  for (const { tested } of engines.map((e) => on(game, e))) {
    if (tested) lines.push(`${tested.result === 'well' ? '**Meridian Verified.** ' : ''}Tested by Meridian's developer: ${said(tested)}`, '');
  }
  const latest = engines.flatMap((e) => on(game, e).latest ?? []).sort((a, b) => Date.parse(a.at) - Date.parse(b.at)).at(-1);
  if (latest) lines.push(`Latest report: ${said(latest)}`, '');
  lines.push(
    `Each player's latest report on each engine counts once. To add yours: ${Object.keys(RESULTS)
      .map((k) => `[${RESULTS[k].words}](${reportLink(repo, k, game)})`)
      .join(' · ')}`,
    '',
    'A script keeps this page from the reports below.',
  );
  return lines.join('\n');
}

function reportComment(report, issue, details, setup) {
  const lines = [`**${RESULTS[report.result].words}**, reported by @${issue.user.login} in #${issue.number}`, ''];
  if (details) lines.push(...details.split('\n').map((l) => `> ${l}`), '');
  lines.push(setup, '');
  lines.push(hidden('meridian-report', report));
  return lines.join('\n');
}

/** community.json: what the app and the site read. */
export function buildData(repo, games, now) {
  const brief = (r) => (r ? { result: RESULTS[r.result].key, meridian: r.app, engine: r.engine, at: r.at } : null);
  const results = ({ totals, fixed, latest, tested }) => ({
    runsWell: totals.well,
    runsWithIssues: totals.issues,
    doesNotStart: totals.nostart,
    fixed: fixed ? { in: fixed.in, version: fixed.version } : null,
    latest: brief(latest),
    // The developer's own latest report that still counts, or null: a game it says runs well is Meridian Verified.
    tested: brief(tested),
  });
  const out = {};
  for (const { number, game } of [...games].sort((a, b) => a.game.appid - b.game.appid)) {
    const meridian = results(on(game, 'meridian'));
    const legacy = results(on(game, 'legacy'));
    out[game.appid] = {
      name: game.name,
      issue: number,
      url: `https://github.com/${repo}/issues/${number}`,
      open: game.open === true,
      regression: game.regression === true,
      // What the game is shown as. The developer's test on the legacy engine stands until there is one on the newer.
      ...(shownBy(game) === 'meridian' ? meridian : legacy),
      tested: meridian.tested ?? legacy.tested,
      engines: { meridian, legacy },
    };
  }
  return { version: 1, updated: now.toISOString(), games: out };
}

// MARK: - The run

/**
 * @param ctx.gh     the repository (see `github()` below; the tests pass a stand-in)
 * @param ctx.steam  (appid) => { name, type } for a game Steam's store lists, or null
 * @param ctx.event  { name, action, issue } from the workflow's event, where it has an issue
 */
export async function run({ gh, steam, repo, event = {}, now = new Date(), recount = false, log = console.log }) {
  const have = new Set((await gh.listLabels()).map((l) => l.name));
  for (const label of LABELS) if (!have.has(label.name)) await gh.createLabel(label);

  const isScript = (user) => user?.login === gh.login;
  // The account the repository belongs to: its reports are the developer's own tests.
  const owner = String(repo).split('/')[0];
  const games = new Map(); // appid -> { number, game }
  const byNumber = new Map();
  for (const issue of await gh.listIssues({ labels: LABEL.game, state: 'all' })) {
    const game = readGame(issue.body);
    if (!game || !(isScript(issue.user) || OWNERS.has(issue.author_association))) {
      log(`#${issue.number} is labelled as a game and has no record: left alone`);
      continue;
    }
    if (games.has(game.appid)) {
      log(`#${issue.number} is a second issue for ${game.appid}: #${games.get(game.appid).number} is used`);
      continue;
    }
    const entry = { number: issue.number, game };
    games.set(game.appid, entry);
    byNumber.set(issue.number, entry);
  }

  // A record without its engines is of a game never counted, or from before they were kept apart.
  for (const entry of [...byNumber.values()]) if (!entry.game.engines) await count(entry);

  // Which games to count again: the one this event is about, and any a person commented on lately.
  const dirty = new Set();
  if (event.issue && byNumber.has(event.issue)) dirty.add(event.issue);
  const hours = event.name === 'schedule' || event.name === 'workflow_dispatch' ? 24 : 2;
  for (const comment of await gh.listRecentComments(new Date(now.getTime() - hours * 3600e3))) {
    if (byNumber.has(comment.issue) && !isScript(comment.user)) dirty.add(comment.issue);
  }
  if (recount) for (const number of byNumber.keys()) dirty.add(number);

  // Every report still waiting, oldest first.
  const waiting = (await gh.listIssues({ labels: LABEL.report, state: 'open' })).sort((a, b) => a.number - b.number);
  for (const issue of waiting) {
    const asked = issue.labels.some((l) => l.name === LABEL.needsInfo);
    const edited = event.name === 'issues' && event.action === 'edited' && event.issue === issue.number;
    if (asked && !edited) continue;
    try {
      const number = await fileReport(issue);
      if (number) dirty.add(number);
    } catch (error) {
      log(`#${issue.number} could not be filed now and stays open: ${error.message}`);
    }
  }

  for (const number of [...dirty].sort((a, b) => a - b)) await count(byNumber.get(number));

  const data = buildData(repo, byNumber.values(), now);
  const stored = await gh.readData();
  const same = stored && JSON.stringify({ ...stored.json, updated: '' }) === JSON.stringify({ ...data, updated: '' });
  if (!same) await gh.writeData(`${JSON.stringify(data, null, 2)}\n`, stored?.sha ?? null);
  return { games: byNumber.size, counted: dirty.size, wrote: !same };

  /** Files one report. Returns the number of the game's issue, or null when the reporter has to add something. */
  async function fileReport(issue) {
    const answers = sections(issue.body);
    const result = resultOf(issue);
    const appid = findAppId(answers.store, issue.body);
    const app = readVersion(answers.meridian);
    const engine = readVersion(answers.engine);
    if (!result) return ask(issue, 'This report has no result. Please file it again with one of the three forms at **New issue**.');
    // Everything a report needs is asked for at once.
    const missing = [];
    if (!appid) missing.push(`the game's Steam store link under "${STORE_HEADING}", for example \`${storeLink(881100)}\``);
    if (!app) missing.push('the version number under "Meridian version", for example `0.22.0`');
    if (!engine) missing.push("the engine's version number, for example `5.0.0`");
    if (missing.length) {
      return ask(issue, `This report can't be filed under its game yet. Edit it and add:\n\n${missing.map((m) => `- ${m}`).join('\n')}\n\nMeridian › Settings › Updates shows both version numbers. The report is filed as soon as it is edited.`);
    }

    let entry = games.get(appid);
    if (!entry) {
      // Steam names the game. A game Steam's store no longer lists keeps the name the report gave.
      const listed = await steam(appid);
      if (listed && listed.type !== 'game' && listed.type !== 'demo') {
        return ask(issue, `That Steam link is for ${listed.type === 'dlc' ? 'downloadable content' : `a ${listed.type}`}, not a game. Edit the report and put the game's own store link under "${STORE_HEADING}".`);
      }
      const name = oneLine(listed?.name ?? issue.title, 120) || `Steam game ${appid}`;
      const game = { appid, name };
      const created = await gh.createIssue({ title: name, body: gameBody(repo, game), labels: [LABEL.game] });
      // A game first heard of because it runs well has nothing to fix.
      if (result === 'well') await gh.updateIssue(created.number, { state: 'closed', state_reason: 'completed' });
      entry = { number: created.number, game };
      games.set(appid, entry);
      byNumber.set(created.number, entry);
      log(`#${created.number} opened for ${name} (${appid})`);
    }

    const { game, number } = entry;
    const setup = [`Meridian ${app}`, engineWords(engine), oneLine(answers.mac, 200)].filter(Boolean).join(' · ');
    const report = { result, reporter: issue.user.login, from: issue.number, at: issue.created_at, app, engine };
    // A run stopped after the comment and before the close must not file the report twice.
    const filed = (await gh.listComments(number)).some((c) => isScript(c.user) && readReport(c.body)?.from === issue.number);
    if (!filed) await gh.createComment(number, reportComment(report, issue, clean(answers.details, 4000), setup));

    const thanks = [`Filed under #${number}, where every report for **${clean(game.name, 200)}** is kept and fixes are announced. Thank you.`];
    const { fixed } = on(game, engineOf(engine));
    if (fixed && result !== 'well' && !counts(report, fixed)) {
      thanks.push(`This was fixed in ${fixedWords(fixed)}, and your report is from an older version. If it still happens after updating, report it again.`);
    }
    const thanked = (await gh.listComments(issue.number)).some((c) => isScript(c.user) && c.body.startsWith(thanks[0]));
    if (!thanked) await gh.createComment(issue.number, thanks.join('\n\n'));
    await gh.updateIssue(issue.number, {
      title: `${game.name}: ${RESULTS[result].words.toLowerCase()}${engineOf(engine) === 'legacy' ? ' on the legacy engine' : ''}`,
      state: 'closed',
      state_reason: 'completed',
      labels: issue.labels.map((l) => l.name).filter((n) => n !== LABEL.needsInfo),
    });
    log(`#${issue.number} filed under #${number}`);
    return number;
  }

  /** Asks the reporter once and leaves the report open until it is edited. */
  async function ask(issue, text) {
    const said = (await gh.listComments(issue.number)).some((c) => isScript(c.user) && c.body === text);
    if (!said) await gh.createComment(issue.number, text);
    const names = issue.labels.map((l) => l.name);
    if (!names.includes(LABEL.needsInfo)) await gh.updateIssue(issue.number, { labels: [...names, LABEL.needsInfo] });
    log(`#${issue.number} needs something from its reporter`);
    return null;
  }

  /** Counts one game's reports again and brings its issue in line: text, labels, open or closed. */
  async function count(entry) {
    const issue = await gh.getIssue(entry.number);
    if (!issue) {
      games.delete(entry.game.appid);
      byNumber.delete(entry.number);
      return;
    }
    const reports = [];
    const fixes = [];
    for (const c of await gh.listComments(entry.number)) {
      if (isScript(c.user)) {
        const report = readReport(c.body);
        if (report) reports.push(report);
      } else if (OWNERS.has(c.author_association)) {
        const fixed = readFixed(c.body);
        if (fixed) fixes.push({ ...fixed, comment: c.id });
      }
    }

    // The issue's title is the game's name (a person may correct it), and an engine's last "/fixed" is
    // its fix: deleting that comment takes the fix back.
    const key = (fixed) => `${fixed.comment} ${fixed.in} ${fixed.version}`;
    const known = new Set([entry.game.fixed, ...Object.keys(ENGINES).map((e) => on(entry.game, e).fixed)].filter(Boolean).map(key));
    const engines = {};
    const news = new Map();
    const since = [];
    for (const engine of Object.keys(ENGINES)) {
      const fixed = fixes.findLast((f) => isFor(f, engine)) ?? null;
      const { current, totals, latest, tested } = summarize(reports.filter((r) => engineOf(r.engine) === engine), fixed, owner);
      engines[engine] = { fixed, totals, latest, tested };
      if (fixed && !known.has(key(fixed))) news.set(key(fixed), fixed);
      if (issue.state === 'closed' && current.some((r) => r.result !== 'well' && Date.parse(r.at) > Date.parse(issue.closed_at))) since.push(engine);
    }
    const game = { appid: entry.game.appid, name: oneLine(issue.title, 120) || entry.game.name, engines };

    let state = issue.state;
    let regression = issue.labels.some((l) => l.name === LABEL.regression);
    if (news.size) {
      // Closed by the fix, unless the other engine still has a problem of its own.
      const left = Object.values(engines).filter((e) => !(e.fixed && news.has(key(e.fixed))) && problems(e.totals) > 0);
      if (!left.length) state = 'closed';
      regression = regression && left.some((e) => e.fixed);
    } else if (since.length) {
      // Closed by a person or by a fix: only a problem reported since then opens it again.
      state = 'open';
      regression = since.some((engine) => engines[engine].fixed);
    }
    game.open = state === 'open';
    game.regression = regression;

    const ours = new Set(LABELS.map((l) => l.name));
    const worn = tier(engines[shownBy(game)].totals);
    const labels = [
      ...issue.labels.map((l) => l.name).filter((n) => !ours.has(n)),
      LABEL.game,
      ...(worn ? [RESULTS[worn].label] : []),
      ...(problems(engines.legacy.totals) > 0 && problems(engines.meridian.totals) === 0 ? [LABEL.legacy] : []),
      ...(regression ? [LABEL.regression] : []),
    ];
    const body = gameBody(repo, game);
    const change = {};
    if (body !== issue.body) change.body = body;
    if (labels.slice().sort().join('\n') !== issue.labels.map((l) => l.name).sort().join('\n')) change.labels = labels;
    if (state !== issue.state) {
      change.state = state;
      if (state === 'closed') change.state_reason = 'completed';
    }
    for (const fixed of news.values()) {
      await gh.createComment(entry.number, `Fixed in ${fixedWords(fixed)}. A problem reported from that version or a later one opens this again.`);
    }
    if (Object.keys(change).length) await gh.updateIssue(entry.number, change);
    entry.game = game;
  }
}

// MARK: - GitHub and Steam

/** The repository over GitHub's REST API, as the workflow's own token. */
export function github({ repo, token, fetch: send = fetch, pause = 1000 }) {
  const api = async (method, path, body) => {
    const response = await send(path.startsWith('http') ? path : `https://api.github.com${path}`, {
      method,
      headers: {
        authorization: `Bearer ${token}`,
        accept: 'application/vnd.github+json',
        'x-github-api-version': '2022-11-28',
        'user-agent': 'meridian-game-reports',
        ...(body ? { 'content-type': 'application/json' } : {}),
      },
      body: body ? JSON.stringify(body) : undefined,
    });
    // 410 is an issue that was deleted.
    if ((response.status === 404 || response.status === 410) && method === 'GET') return null;
    if (!response.ok) throw new Error(`${method} ${path}: ${response.status} ${(await response.text()).slice(0, 300)}`);
    // GitHub asks for a second between requests that create something.
    if (method !== 'GET' && pause) await new Promise((done) => setTimeout(done, pause));
    return response.status === 204 ? null : response.json();
  };
  const all = async (path) => {
    const out = [];
    for (let page = 1; page <= 100; page += 1) {
      const batch = (await api('GET', `${path}${path.includes('?') ? '&' : '?'}per_page=100&page=${page}`)) ?? [];
      out.push(...batch);
      if (batch.length < 100) break;
    }
    return out;
  };
  const r = `/repos/${repo}`;
  const b64 = (text) => Buffer.from(text, 'utf8').toString('base64');
  return {
    login: 'github-actions[bot]',
    listLabels: () => all(`${r}/labels`),
    createLabel: (label) => api('POST', `${r}/labels`, label),
    listIssues: async ({ labels, state }) =>
      (await all(`${r}/issues?labels=${encodeURIComponent(labels)}&state=${state}&sort=created&direction=asc`)).filter((i) => !i.pull_request),
    getIssue: (number) => api('GET', `${r}/issues/${number}`),
    createIssue: (issue) => api('POST', `${r}/issues`, issue),
    updateIssue: (number, change) => api('PATCH', `${r}/issues/${number}`, change),
    listComments: (number) => all(`${r}/issues/${number}/comments`),
    createComment: (number, body) => api('POST', `${r}/issues/${number}/comments`, { body }),
    listRecentComments: async (since) =>
      (await all(`${r}/issues/comments?since=${since.toISOString()}&sort=updated&direction=asc`)).map((c) => ({
        ...c,
        issue: Number(c.issue_url.split('/').pop()),
      })),
    readData: async () => {
      const file = await api('GET', `${r}/contents/${DATA_PATH}?ref=${DATA_BRANCH}`);
      if (!file) return null;
      try {
        // A file over 1 MB comes without its content.
        const text = file.content ? Buffer.from(file.content, 'base64').toString('utf8') : await (await send(file.download_url)).text();
        return { sha: file.sha, json: JSON.parse(text) };
      } catch {
        return { sha: file.sha, json: null };
      }
    },
    writeData: async (text, sha) => {
      const message = 'Game reports: the list of games';
      if (await api('GET', `${r}/git/ref/heads/${DATA_BRANCH}`)) {
        return api('PUT', `${r}/contents/${DATA_PATH}`, { message, content: b64(text), branch: DATA_BRANCH, ...(sha ? { sha } : {}) });
      }
      // The branch's first commit has no parent: it holds this list and nothing of the source.
      const readme = `This branch holds ${DATA_PATH}: how games run in Meridian, counted from players' reports in this repository's issues.\nA script writes it (.github/scripts/compat-reports.mjs on the main branch). Changes made here by hand are overwritten.\n`;
      const tree = await api('POST', `${r}/git/trees`, {
        tree: [
          { path: DATA_PATH, mode: '100644', type: 'blob', content: text },
          { path: 'README.md', mode: '100644', type: 'blob', content: readme },
        ],
      });
      const commit = await api('POST', `${r}/git/commits`, { message, tree: tree.sha, parents: [] });
      return api('POST', `${r}/git/refs`, { ref: `refs/heads/${DATA_BRANCH}`, sha: commit.sha });
    },
  };
}

/** Steam's store, asked what a number is. Null when the store lists no such thing; throws when it can't be asked. */
export async function steamStore(appid, send = fetch) {
  const response = await send(`https://store.steampowered.com/api/appdetails?appids=${appid}&filters=basic&l=english`, {
    headers: { 'user-agent': 'meridian-game-reports' },
    signal: AbortSignal.timeout(20000),
  });
  if (!response.ok) throw new Error(`Steam's store answered ${response.status}`);
  const entry = (await response.json())?.[appid];
  if (!entry || typeof entry.success !== 'boolean') throw new Error("Steam's store gave an answer this script can't read");
  return entry.success && entry.data?.name ? { name: entry.data.name, type: entry.data.type } : null;
}

async function main() {
  const repo = process.env.GITHUB_REPOSITORY;
  const token = process.env.GITHUB_TOKEN;
  if (!repo || !token) throw new Error('GITHUB_REPOSITORY and GITHUB_TOKEN must be set');
  const payload = process.env.GITHUB_EVENT_PATH ? JSON.parse(await readFile(process.env.GITHUB_EVENT_PATH, 'utf8')) : {};
  const event = { name: process.env.GITHUB_EVENT_NAME ?? '', action: payload.action ?? '', issue: payload.issue?.number ?? null };
  const done = await run({ gh: github({ repo, token }), steam: steamStore, repo, event, recount: process.env.RECOUNT === 'true' });
  console.log(`${done.games} games, ${done.counted} counted again, list ${done.wrote ? 'written' : 'unchanged'}`);
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  main().catch((error) => {
    console.error(error);
    process.exitCode = 1;
  });
}
