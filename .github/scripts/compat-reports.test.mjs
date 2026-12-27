// Run with: node --test .github/scripts/
// The repository here is a stand-in kept in memory; the script under test is the one the workflow runs.

import assert from 'node:assert/strict';
import { test } from 'node:test';
import { LABEL, RESULTS, clean, compareVersions, engineOf, findAppId, readFixed, readGame, readReport, readVersion, run, sections, tier } from './compat-reports.mjs';

const REPO = 'someone/games';
const BOT = { login: 'github-actions[bot]' };
const PEAK = 'https://store.steampowered.com/app/3527290/';

/** A report's text as GitHub writes a submitted form. */
const form = ({ store = PEAK, details = '', meridian = '0.22.0', engine = '5.0.0', mac = 'Mac Studio, macOS 27.2.1', heading = 'What goes wrong', engineHeading = 'Meridian Engine version' } = {}) =>
  `### Steam store link\n\n${store}\n\n### ${heading}\n\n${details || '_No response_'}\n\n### Meridian version\n\n${meridian}\n\n### ${engineHeading}\n\n${engine}\n\n### Mac and macOS\n\n${mac}\n\n### Before you submit\n\n- [x] This issue contains no license key and no email address.\n`;

function repository() {
  let clock = Date.parse('2026-12-11T12:00:00Z');
  const tick = () => new Date((clock += 60_000)).toISOString();
  const copy = (value) => structuredClone(value);
  const world = { issues: new Map(), comments: [], labels: [], data: null, writes: 0, steamAsked: 0 };
  const names = (labels) => labels.map((name) => ({ name }));

  const open = ({ title, body, labels, user, association }) => {
    const number = world.issues.size + 1;
    const issue = { number, title, body, labels: names(labels), user, author_association: association, state: 'open', created_at: tick(), closed_at: null };
    world.issues.set(number, issue);
    return copy(issue);
  };
  const comment = (issue, body, user, association) => {
    const at = tick();
    world.comments.push({ id: world.comments.length + 1, issue, body, user, author_association: association, created_at: at, updated_at: at });
  };

  const gh = {
    login: BOT.login,
    listLabels: async () => copy(world.labels),
    createLabel: async (label) => void world.labels.push(label),
    listIssues: async ({ labels, state }) =>
      [...world.issues.values()].filter((i) => i.labels.some((l) => l.name === labels) && (state === 'all' || i.state === state)).map(copy),
    getIssue: async (number) => (world.issues.has(number) ? copy(world.issues.get(number)) : null),
    createIssue: async (issue) => open({ ...issue, user: BOT, association: 'NONE' }),
    updateIssue: async (number, change) => {
      const issue = world.issues.get(number);
      if (world.failNextClose && change.state === 'closed') {
        world.failNextClose = false;
        throw new Error('GitHub answered 502');
      }
      if (change.title != null) issue.title = change.title;
      if (change.body != null) issue.body = change.body;
      if (change.labels) issue.labels = names(change.labels);
      if (change.state && change.state !== issue.state) {
        issue.state = change.state;
        issue.closed_at = change.state === 'closed' ? tick() : null;
      }
    },
    listComments: async (number) => world.comments.filter((c) => c.issue === number).map(copy),
    createComment: async (number, body) => comment(number, body, BOT, 'NONE'),
    listRecentComments: async (since) => world.comments.filter((c) => Date.parse(c.updated_at) >= since.getTime()).map(copy),
    readData: async () => world.data && { sha: `sha${world.writes}`, json: JSON.parse(world.data) },
    writeData: async (text) => {
      world.data = text;
      world.writes += 1;
    },
  };

  const steamGames = { 3527290: { name: 'PEAK', type: 'game' }, 881100: { name: 'Noita', type: 'game' }, 555: { name: 'PEAK Soundtrack', type: 'dlc' } };
  let steamDown = false;
  const steam = async (appid) => {
    world.steamAsked += 1;
    if (steamDown) throw new Error('timed out');
    return steamGames[appid] ?? null;
  };

  return {
    world,
    /** A player submits one of the three forms. */
    report: (result, who, fields = {}, title = 'my report') =>
      open({ title, body: form(fields), labels: [LABEL.report, RESULTS[result].label], user: { login: who }, association: 'NONE' }).number,
    say: (issue, body, who, association = 'NONE') => comment(issue, body, { login: who }, association),
    close: (number) => gh.updateIssue(number, { state: 'closed' }),
    edit: (number, body) => void (world.issues.get(number).body = body),
    steamDown: (down) => void (steamDown = down),
    go: (event = { name: 'schedule' }, options = {}) => run({ gh, steam, repo: REPO, event, now: new Date(clock), log: () => {}, ...options }),
    issue: (number) => world.issues.get(number),
    labels: (number) => world.issues.get(number).labels.map((l) => l.name).sort(),
    comments: (number) => world.comments.filter((c) => c.issue === number),
    games: () => [...world.issues.values()].filter((i) => i.labels.some((l) => l.name === LABEL.game)),
    data: () => JSON.parse(world.data),
  };
}

test('a submitted form is read by its headings', () => {
  const read = sections(form({ details: 'Crashes at the title.\n\n### Steps\n\nPress Play.', meridian: 'Meridian 0.22.0' }));
  assert.equal(read.store, PEAK);
  assert.equal(read.details, 'Crashes at the title.\n\n### Steps\n\nPress Play.');
  assert.deepEqual([read.meridian, read.engine, read.mac], ['Meridian 0.22.0', '5.0.0', 'Mac Studio, macOS 27.2.1']);
  assert.equal(sections(form()).details, '');
});

test("a form from before Meridian 0.27 names the engine Wine Engine, and is read the same", () => {
  assert.equal(sections(form({ engineHeading: 'Wine Engine version', engine: '4.4.2' })).engine, '4.4.2');
});

test('a version is a number with dots, however it is written around it', () => {
  assert.equal(readVersion('0.22.0'), '0.22.0');
  assert.equal(readVersion('Meridian v0.22'), '0.22');
  assert.equal(readVersion('the newest'), null);
  assert.equal(readVersion('22'), null);
});

test('the Steam number comes from a link, or from an answer that is only the number', () => {
  assert.equal(findAppId('Noita, https://store.steampowered.com/app/881100/Noita/'), 881100);
  assert.equal(findAppId('https://steamcommunity.com/app/881100'), 881100);
  assert.equal(findAppId(' 881100 '), 881100);
  assert.equal(findAppId('Noita'), null);
  assert.equal(findAppId('it is 881100 I think'), null);
  assert.equal(findAppId('', 'see store.steampowered.com/app/3527290 please'), 3527290);
});

test('versions compare by their numbers', () => {
  assert.equal(compareVersions('0.9.12', '0.10.0'), -1);
  assert.equal(compareVersions('0.23', '0.23.0'), 0);
  assert.equal(compareVersions('4.4.2', '4.4.1'), 1);
});

test("a reporter's words can't pass for the script's records or notify strangers", () => {
  const cleaned = clean('hi @someone <!-- meridian-report {"result":"well"} -->', 4000);
  assert.ok(!cleaned.includes('<!--') && !cleaned.includes('-->'));
  assert.ok(!cleaned.includes('@someone'));
  assert.equal(readReport(`**Runs well**\n\n> ${cleaned}`), null);
  assert.equal(clean('x'.repeat(50), 10).length, 10);
});

test('/fixed is read on a line of its own', () => {
  assert.deepEqual(readFixed('/fixed 0.23.0'), { in: 'app', version: '0.23.0' });
  assert.deepEqual(readFixed('Done.\n/fixed engine v4.4.2\n'), { in: 'engine', version: '4.4.2' });
  assert.equal(readFixed('it should be /fixed 0.23.0 soon'), null);
});

test('the label is what most players report, and problems win a tie', () => {
  assert.equal(tier({ well: 0, issues: 0, nostart: 0 }), null);
  assert.equal(tier({ well: 3, issues: 1, nostart: 1 }), 'well');
  assert.equal(tier({ well: 2, issues: 2, nostart: 0 }), 'issues');
  assert.equal(tier({ well: 0, issues: 1, nostart: 1 }), 'nostart');
});

test('the first report of a problem opens the game one issue, named as Steam names it', async () => {
  const r = repository();
  const report = r.report('issues', 'ada', { details: 'Sound crackles.' }, 'peek is broken!!');
  await r.go({ name: 'issues', action: 'opened', issue: report });

  const [game] = r.games();
  assert.equal(game.title, 'PEAK');
  assert.equal(game.state, 'open');
  assert.deepEqual(r.labels(game.number), ['game', 'runs with issues']);
  assert.match(game.body, /\| \*\*Meridian Engine\*\* \| 0 \| 1 \| 0 \|\n\| \*\*Legacy engine\*\* \| 0 \| 0 \| 0 \|/);
  assert.match(game.body, /template=2-runs-with-issues\.yml&title=PEAK&store=https%3A%2F%2Fstore\.steampowered\.com%2Fapp%2F3527290%2F/);

  const [filed] = r.comments(game.number);
  assert.match(filed.body, /^\*\*Runs with issues\*\*, reported by @ada in #1\n\n> Sound crackles\.\n\nMeridian 0\.22\.0 · Meridian Engine 5\.0\.0 · Mac Studio, macOS 27\.2\.1\n/);
  assert.equal(readReport(filed.body).app, '0.22.0');

  assert.equal(r.issue(report).state, 'closed');
  assert.equal(r.issue(report).title, 'PEAK: runs with issues');
  assert.match(r.comments(report)[0].body, /^Filed under #2, where every report for \*\*PEAK\*\* is kept/);
  const onNew = {
    runsWell: 0, runsWithIssues: 1, doesNotStart: 0, fixed: null,
    latest: { result: 'runsWithIssues', meridian: '0.22.0', engine: '5.0.0', at: r.issue(report).created_at },
    tested: null,
  };
  assert.deepEqual(r.data().games[3527290], {
    name: 'PEAK', issue: 2, url: 'https://github.com/someone/games/issues/2', open: true,
    regression: false, ...onNew,
    engines: { meridian: onNew, legacy: { runsWell: 0, runsWithIssues: 0, doesNotStart: 0, fixed: null, latest: null, tested: null } },
  });
});

test('every later report for the game goes to the same issue, however it is titled', async () => {
  const r = repository();
  r.report('issues', 'ada', { details: 'Sound crackles.' }, 'PEAK');
  r.report('well', 'bo', { heading: 'Anything worth knowing' }, 'Peak (the climbing one)');
  r.report('well', 'cy', { store: '3527290', heading: 'Anything worth knowing' }, 'PEEK');
  await r.go();
  assert.equal(r.games().length, 1);
  assert.equal(r.world.steamAsked, 1, 'Steam is asked once, when the game is first heard of');
  assert.deepEqual(r.labels(r.games()[0].number), ['game', 'runs well']);
  assert.equal(r.games()[0].state, 'open', 'a reported problem keeps it open until a person closes it');
  assert.equal(r.data().games[3527290].runsWell, 2);
});

test('a game first heard of because it runs well has an issue that is closed', async () => {
  const r = repository();
  r.report('well', 'ada', { store: 'https://store.steampowered.com/app/881100/', heading: 'Anything worth knowing' });
  await r.go();
  const [game] = r.games();
  assert.equal(game.title, 'Noita');
  assert.equal(game.state, 'closed');
  assert.deepEqual(r.labels(game.number), ['game', 'runs well']);
  assert.equal(r.data().games[881100].open, false);
});

test('a second run changes nothing', async () => {
  const r = repository();
  r.report('nostart', 'ada', { details: 'Black window.', heading: 'What happens' });
  await r.go();
  const before = JSON.stringify([...r.world.issues.values()]) + r.world.comments.length + r.world.writes;
  const again = await r.go({ name: 'schedule' }, { recount: true });
  assert.equal(JSON.stringify([...r.world.issues.values()]) + r.world.comments.length + r.world.writes, before);
  assert.equal(again.wrote, false);
});

test('a run that stops half way through a report files it once', async () => {
  const r = repository();
  r.report('nostart', 'ada', { details: 'Black window.', heading: 'What happens' });
  await r.go();
  const game = r.games()[0].number;
  const report = r.report('nostart', 'bo', { details: 'Same here.', heading: 'What happens' });
  r.world.failNextClose = true;
  await r.go();
  assert.equal(r.issue(report).state, 'open', 'the close failed');
  await r.go();
  assert.equal(r.issue(report).state, 'closed');
  assert.equal(r.comments(game).filter((c) => readReport(c.body)?.from === report).length, 1);
  assert.equal(r.comments(report).length, 1);
  assert.equal(r.data().games[3527290].doesNotStart, 2);
});

test("a player's latest report is the one that counts", async () => {
  const r = repository();
  r.report('nostart', 'ada', { details: 'Black window.', heading: 'What happens' });
  await r.go();
  r.report('well', 'ada', { heading: 'Anything worth knowing' });
  await r.go();
  const game = r.data().games[3527290];
  assert.deepEqual([game.runsWell, game.runsWithIssues, game.doesNotStart], [1, 0, 0]);
  assert.equal(game.open, true, 'a person closes it');
});

test('a report missing what it needs waits for its reporter, and is filed once edited', async () => {
  const r = repository();
  const report = r.report('issues', 'ada', { store: 'PEAK', details: 'Sound crackles.', meridian: 'the newest', engine: 'no idea' });
  await r.go({ name: 'issues', action: 'opened', issue: report });
  await r.go();
  assert.equal(r.games().length, 0);
  assert.equal(r.data().games[3527290], undefined, 'nothing is counted');
  assert.equal(r.issue(report).state, 'open');
  assert.ok(r.labels(report).includes('needs info'));
  assert.equal(r.comments(report).length, 1, 'asked once, for everything');
  assert.match(r.comments(report)[0].body, /Steam store link[^]*"Meridian version"[^]*the engine's version number/);

  r.edit(report, form({ details: 'Sound crackles.', engine: 'no idea' }));
  await r.go({ name: 'issues', action: 'edited', issue: report });
  assert.equal(r.issue(report).state, 'open', 'still one thing missing');
  assert.equal(r.comments(report).length, 2);
  assert.ok(!r.comments(report)[1].body.includes('Steam store link'));

  r.edit(report, form({ details: 'Sound crackles.' }));
  await r.go({ name: 'issues', action: 'edited', issue: report });
  assert.equal(r.games().length, 1);
  assert.equal(r.issue(report).state, 'closed');
  assert.ok(!r.labels(report).includes('needs info'));
});

test("a link to something that isn't a game is asked about, and Steam being unreachable loses nothing", async () => {
  const r = repository();
  const dlc = r.report('issues', 'ada', { store: 'https://store.steampowered.com/app/555/', details: 'x' });
  await r.go();
  assert.match(r.comments(dlc)[0].body, /downloadable content, not a game/);

  const other = repository();
  const report = other.report('issues', 'bo', { details: 'x' });
  other.steamDown(true);
  await other.go();
  assert.equal(other.issue(report).state, 'open');
  assert.deepEqual(other.labels(report), ['report', 'runs with issues']);
  assert.equal(other.comments(report).length, 0);
  other.steamDown(false);
  await other.go();
  assert.equal(other.issue(report).state, 'closed');
});

test('a game Steam no longer lists keeps the name its report gave', async () => {
  const r = repository();
  r.report('well', 'ada', { store: 'https://store.steampowered.com/app/12345/', heading: 'Anything worth knowing' }, 'An Old Game');
  await r.go();
  assert.equal(r.games()[0].title, 'An Old Game');
});

test('/fixed by the owner closes the issue and says so once; anyone else is ignored', async () => {
  const r = repository();
  r.report('issues', 'ada', { details: 'Sound crackles.' });
  await r.go();
  const game = r.games()[0].number;

  r.say(game, '/fixed 9.9.9', 'mallory');
  await r.go({ name: 'issue_comment', action: 'created', issue: game });
  assert.equal(r.issue(game).state, 'open');

  r.say(game, 'Found it.\n/fixed 0.23.0', 'owner', 'OWNER');
  await r.go({ name: 'issue_comment', action: 'created', issue: game });
  await r.go({ name: 'schedule' }, { recount: true });
  assert.equal(r.issue(game).state, 'closed');
  assert.equal(r.comments(game).filter((c) => c.body.startsWith('Fixed in Meridian 0.23.0.')).length, 1);
  assert.match(r.issue(game).body, /\*\*Fixed in Meridian 0\.23\.0\.\*\*/);
  const data = r.data().games[3527290];
  assert.deepEqual(data.fixed, { in: 'app', version: '0.23.0' });
  assert.deepEqual([data.runsWell, data.runsWithIssues, data.doesNotStart], [0, 0, 0], 'older reports stop counting');
  assert.deepEqual(r.labels(game), ['game']);
});

test('after a fix, an old version changes nothing and a new one opens the issue again as a regression', async () => {
  const r = repository();
  r.report('issues', 'ada', { details: 'Sound crackles.' });
  await r.go();
  const game = r.games()[0].number;
  r.say(game, '/fixed 0.23.0', 'owner', 'OWNER');
  await r.go({ name: 'issue_comment', action: 'created', issue: game });

  const old = r.report('issues', 'bo', { details: 'Sound crackles for me too.' });
  await r.go();
  assert.equal(r.issue(game).state, 'closed');
  assert.match(r.comments(old)[0].body, /This was fixed in Meridian 0\.23\.0, and your report is from an older version\./);
  assert.equal(r.data().games[3527290].runsWithIssues, 0);

  r.report('well', 'cy', { meridian: '0.23.0', heading: 'Anything worth knowing' });
  await r.go();
  assert.equal(r.issue(game).state, 'closed');
  assert.deepEqual(r.labels(game), ['game', 'runs well']);

  r.report('issues', 'bo', { details: 'Crackles again.', meridian: '0.23.1' });
  await r.go();
  assert.equal(r.issue(game).state, 'open');
  assert.deepEqual(r.labels(game), ['game', 'regression', 'runs with issues']);
  const data = r.data().games[3527290];
  assert.deepEqual([data.runsWell, data.runsWithIssues, data.open, data.regression], [1, 1, true, true]);
});

test('an engine fix is judged by the engine version', async () => {
  const r = repository();
  r.report('nostart', 'ada', { details: 'Black window.', heading: 'What happens' });
  await r.go();
  const game = r.games()[0].number;
  r.say(game, '/fixed engine 5.0.1', 'owner', 'OWNER');
  await r.go({ name: 'issue_comment', action: 'created', issue: game });
  assert.match(r.comments(game).at(-1).body, /^Fixed in Meridian Engine 5\.0\.1\./);

  r.report('nostart', 'bo', { details: 'Still black.', meridian: '0.24.0', engine: '5.0.0', heading: 'What happens' });
  await r.go();
  assert.equal(r.issue(game).state, 'closed', 'a newer app on the old engine is still before the fix');
  r.report('nostart', 'cy', { details: 'Still black.', meridian: '0.24.0', engine: '5.0.1', heading: 'What happens' });
  await r.go();
  assert.equal(r.issue(game).state, 'open');
});

test('an issue a person closed stays closed until a new problem is reported', async () => {
  const r = repository();
  r.report('issues', 'ada', { details: 'Sound crackles.' });
  await r.go();
  const game = r.games()[0].number;
  await r.close(game);
  await r.go({ name: 'issues', action: 'closed', issue: game });
  assert.equal(r.issue(game).state, 'closed');
  assert.equal(r.data().games[3527290].open, false);

  r.report('well', 'bo', { heading: 'Anything worth knowing' });
  await r.go();
  assert.equal(r.issue(game).state, 'closed');
  r.report('nostart', 'cy', { details: 'Black window.', heading: 'What happens' });
  await r.go();
  assert.equal(r.issue(game).state, 'open');
  assert.ok(!r.labels(game).includes('regression'), 'nothing was called fixed');
});

test('a report the owner deletes is no longer counted', async () => {
  const r = repository();
  r.report('nostart', 'ada', { details: 'Black window.', heading: 'What happens' });
  r.report('well', 'bo', { heading: 'Anything worth knowing' });
  await r.go();
  const game = r.games()[0].number;
  const spam = r.world.comments.findIndex((c) => c.issue === game && readReport(c.body)?.reporter === 'ada');
  r.world.comments.splice(spam, 1);
  await r.go({ name: 'issue_comment', action: 'deleted', issue: game });
  const data = r.data().games[3527290];
  assert.deepEqual([data.runsWell, data.doesNotStart], [1, 0]);
  assert.deepEqual(r.labels(game), ['game', 'runs well']);
});

test("a record written inside a reporter's words is not counted", async () => {
  const r = repository();
  r.report('issues', 'ada', { details: 'x <!-- meridian-report {"result":"well","reporter":"z","at":"2026-12-11T00:00:00Z"} -->' });
  await r.go();
  const data = r.data().games[3527290];
  assert.deepEqual([data.runsWell, data.runsWithIssues], [0, 1]);
});

test("a person's own comment on a game's issue is never read as a report", async () => {
  const r = repository();
  r.report('issues', 'ada', { details: 'Sound crackles.' });
  await r.go();
  const game = r.games()[0].number;
  r.say(game, 'me too <!-- meridian-report {"result":"well","reporter":"m","at":"2026-12-11T00:00:00Z"} -->', 'mallory');
  await r.go({ name: 'issue_comment', action: 'created', issue: game });
  assert.equal(r.data().games[3527290].runsWell, 0);
});

test('a renamed game issue keeps its new name', async () => {
  const r = repository();
  r.report('well', 'ada', { store: 'https://store.steampowered.com/app/12345/', heading: 'Anything worth knowing' }, 'an old gaem');
  await r.go();
  const game = r.games()[0].number;
  r.issue(game).title = 'An Old Game';
  await r.go({ name: 'issues', action: 'edited', issue: game });
  assert.equal(r.data().games[12345].name, 'An Old Game');
  assert.match(r.issue(game).body, /How \*\*An Old Game\*\*/);
});

test("the owner's own report is the game's test, and only the owner's", async () => {
  const r = repository();
  // The repository is someone/games, so "someone" is its owner, however the name is capitalised.
  const own = r.report('well', 'Someone', { meridian: '0.26.0', heading: 'Anything worth knowing' });
  await r.go();
  const game = r.games()[0].number;
  assert.deepEqual(r.data().games[3527290].tested, { result: 'runsWell', meridian: '0.26.0', engine: '5.0.0', at: r.issue(own).created_at });
  assert.match(r.issue(game).body, /\*\*Meridian Verified\.\*\* Tested by Meridian's developer: runs well, Meridian 0\.26\.0, Meridian Engine 5\.0\.0, 11 December 2026\./);
  assert.equal(r.data().games[3527290].runsWell, 1, 'it counts as any report does');

  // What players report changes the counts and never the test.
  r.report('issues', 'ada', { details: 'Sound crackles.', meridian: '0.26.0' });
  await r.go();
  const after = r.data().games[3527290];
  assert.deepEqual([after.runsWell, after.runsWithIssues], [1, 1]);
  assert.equal(after.tested.result, 'runsWell');
  assert.equal(after.latest.result, 'runsWithIssues');

  // A game the owner never reported has no test.
  r.report('well', 'ada', { store: 'https://store.steampowered.com/app/881100/', heading: 'Anything worth knowing' });
  await r.go();
  assert.equal(r.data().games[881100].tested, null);
  assert.doesNotMatch(r.games().find((g) => g.title === 'Noita').body, /Meridian Verified|Tested by/);
});

test("the owner's latest report is the test, and a fix drops one from before it", async () => {
  const r = repository();
  r.report('well', 'someone', { meridian: '0.26.0', heading: 'Anything worth knowing' });
  await r.go();
  const game = r.games()[0].number;

  r.report('issues', 'someone', { details: 'The music stops.', meridian: '0.26.1' });
  await r.go();
  assert.equal(r.data().games[3527290].tested.result, 'runsWithIssues');
  assert.match(r.issue(game).body, /Tested by Meridian's developer: runs with issues, Meridian 0\.26\.1/);
  assert.doesNotMatch(r.issue(game).body, /Meridian Verified/);

  r.say(game, '/fixed 0.27.0', 'someone', 'OWNER');
  await r.go({ name: 'issue_comment', action: 'created', issue: game });
  assert.equal(r.data().games[3527290].tested, null, 'a test from before the fix no longer stands');

  r.report('well', 'someone', { meridian: '0.27.0', heading: 'Anything worth knowing' });
  await r.go();
  assert.equal(r.data().games[3527290].tested.result, 'runsWell');
  assert.match(r.issue(game).body, /\*\*Meridian Verified\.\*\*/);
});

// MARK: - Two engines

const LEGACY = { engine: '4.4.4' };
const counted = (side) => [side.runsWell, side.runsWithIssues, side.doesNotStart];

test('an engine is told by its version', () => {
  assert.deepEqual(['4.4.4', '4.3.2', '5.0.0', '10.1.0'].map(engineOf), ['legacy', 'legacy', 'meridian', 'meridian']);
});

test("a game has one issue, a player's report on each engine counts, and the newer engine is what it is shown as", async () => {
  const r = repository();
  const old = r.report('nostart', 'ada', { ...LEGACY, details: 'Black window.', heading: 'What happens' });
  await r.go();
  const game = r.games()[0].number;
  assert.deepEqual(counted(r.data().games[3527290]), [0, 0, 1], 'with nobody on the newer engine, the legacy one stands in');
  assert.deepEqual(r.labels(game), ['does not start', 'game', 'legacy engine']);
  assert.equal(r.issue(old).title, "PEAK: doesn't start on the legacy engine");
  assert.match(r.comments(game)[0].body, /Meridian 0\.22\.0 · legacy engine 4\.4\.4 · Mac Studio/);

  r.report('well', 'ada', { heading: 'Anything worth knowing' });
  await r.go();
  assert.equal(r.games().length, 1);
  const { engines, ...shown } = r.data().games[3527290];
  assert.deepEqual([counted(engines.meridian), counted(engines.legacy), counted(shown)], [[1, 0, 0], [0, 0, 1], [1, 0, 0]]);
  assert.match(r.issue(game).body, /\| \*\*Meridian Engine\*\* \| 1 \| 0 \| 0 \|\n\| \*\*Legacy engine\*\* \| 0 \| 0 \| 1 \|/);
  assert.deepEqual(r.labels(game), ['game', 'legacy engine', 'runs well'], 'what is left to fix is on the legacy engine');
  assert.equal(r.issue(game).state, 'open');

  r.report('issues', 'bo', { details: 'Sound crackles.' });
  await r.go();
  assert.deepEqual(r.labels(game), ['game', 'runs with issues'], 'both engines have a problem now');
});

test('a fix in one engine says nothing of the other, and the issue closes when neither has a problem left', async () => {
  const r = repository();
  r.report('nostart', 'ada', { ...LEGACY, details: 'Black window.', heading: 'What happens' });
  r.report('issues', 'bo', { details: 'Sound crackles.' });
  await r.go();
  const game = r.games()[0].number;

  r.say(game, '/fixed engine 5.0.1', 'owner', 'OWNER');
  await r.go({ name: 'issue_comment', action: 'created', issue: game });
  let { engines } = r.data().games[3527290];
  assert.deepEqual([counted(engines.meridian), counted(engines.legacy)], [[0, 0, 0], [0, 0, 1]]);
  assert.deepEqual([engines.meridian.fixed, engines.legacy.fixed], [{ in: 'engine', version: '5.0.1' }, null]);
  assert.equal(r.issue(game).state, 'open', "the legacy engine's problem is still there");
  assert.deepEqual(r.labels(game), ['game', 'legacy engine']);

  r.say(game, '/fixed engine 4.4.5', 'owner', 'OWNER');
  await r.go({ name: 'issue_comment', action: 'created', issue: game });
  assert.equal(r.issue(game).state, 'closed');
  assert.match(r.comments(game).at(-1).body, /^Fixed in legacy engine 4\.4\.5\./);

  // Newer than the legacy fix by its number, and nothing to do with it.
  const late = r.report('issues', 'cy', { details: 'Sound crackles.', engine: '5.0.0' });
  await r.go();
  assert.equal(r.issue(game).state, 'closed');
  assert.match(r.comments(late)[0].body, /This was fixed in Meridian Engine 5\.0\.1, and your report is from an older version\./);

  r.report('nostart', 'ada', { engine: '4.4.5', details: 'Still black.', heading: 'What happens' });
  await r.go();
  assert.equal(r.issue(game).state, 'open');
  assert.deepEqual(r.labels(game), ['game', 'legacy engine', 'regression']);

  // Fixing the engine that came back takes the mark off, one comment for each fix.
  r.say(game, '/fixed engine 4.4.6', 'owner', 'OWNER');
  await r.go({ name: 'issue_comment', action: 'created', issue: game });
  await r.go({ name: 'schedule' }, { recount: true });
  assert.equal(r.issue(game).state, 'closed');
  assert.deepEqual(r.labels(game), ['game']);
  assert.equal(r.comments(game).filter((c) => c.body.startsWith('Fixed in ')).length, 3);
});

test('a fix in Meridian is one for both engines, and is said once', async () => {
  const r = repository();
  r.report('nostart', 'ada', { ...LEGACY, details: 'Black window.', heading: 'What happens' });
  r.report('nostart', 'bo', { details: 'Black window.', heading: 'What happens' });
  await r.go();
  const game = r.games()[0].number;
  r.say(game, '/fixed 0.23.0', 'owner', 'OWNER');
  await r.go({ name: 'issue_comment', action: 'created', issue: game });
  const { engines } = r.data().games[3527290];
  assert.deepEqual([counted(engines.meridian), counted(engines.legacy)], [[0, 0, 0], [0, 0, 0]]);
  assert.equal(r.issue(game).state, 'closed');
  assert.equal(r.comments(game).filter((c) => c.body.startsWith('Fixed in Meridian 0.23.0.')).length, 1);
  assert.equal(r.issue(game).body.split('**Fixed in ').length, 2);
});

test("the owner's test on the legacy engine stands until there is one on the newer", async () => {
  const r = repository();
  r.report('well', 'someone', { ...LEGACY, heading: 'Anything worth knowing' });
  r.report('well', 'ada', { heading: 'Anything worth knowing' });
  await r.go();
  assert.equal(r.data().games[3527290].tested.engine, '4.4.4');
  assert.equal(r.data().games[3527290].latest.engine, '5.0.0');
  r.report('issues', 'someone', { details: 'Sound crackles.' });
  await r.go();
  const { tested, engines } = r.data().games[3527290];
  assert.deepEqual([tested.result, engines.legacy.tested.result], ['runsWithIssues', 'runsWell']);
});

test('an issue from before the engines were kept apart is counted again, and its fix is not announced twice', async () => {
  const r = repository();
  r.report('nostart', 'ada', { engine: '4.4.2', details: 'Black window.', heading: 'What happens' });
  await r.go();
  const game = r.games()[0].number;
  r.say(game, '/fixed engine 4.4.4', 'owner', 'OWNER');
  await r.go({ name: 'issue_comment', action: 'created', issue: game });
  const { comment } = readGame(r.issue(game).body).engines.legacy.fixed;
  // Its record as the script wrote it until then.
  const old = { appid: 3527290, name: 'PEAK', fixed: { in: 'engine', version: '4.4.4', comment }, totals: { well: 0, issues: 0, nostart: 0 }, latest: null, tested: null, open: false, regression: false };
  r.issue(game).body = `<!-- meridian-game ${JSON.stringify(old)} -->\nHow **PEAK** runs`;
  const said = r.comments(game).length;
  await r.go();
  assert.equal(r.comments(game).length, said);
  assert.equal(r.issue(game).state, 'closed');
  assert.deepEqual(r.data().games[3527290].engines.legacy.fixed, { in: 'engine', version: '4.4.4' });
});
