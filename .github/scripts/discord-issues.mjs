import { readFileSync, appendFileSync } from 'node:fs';
import { setTimeout as wait } from 'node:timers/promises';
import assert from 'node:assert/strict';

import { createCipheriv, createDecipheriv, randomBytes } from 'node:crypto';

// Bind each encrypted message ID to its issue. Public index data contains no webhook or raw ID.
function idCipher(number, iv, encrypt) {
  const key = Buffer.from(process.env.DISCORD_ISSUE_INDEX_KEY, 'base64');
  const cipher = (encrypt ? createCipheriv : createDecipheriv)('aes-256-gcm', key, iv);
  cipher.setAAD(Buffer.from('RocketSwap/issues/' + number));
  return cipher;
}

function seal(number, id) {
  if (!/^\d{17,20}$/.test(id)) throw new Error('Invalid message ID.');
  const iv = randomBytes(12);
  const cipher = idCipher(number, iv, true);
  const encrypted = Buffer.concat([cipher.update(id, 'utf8'), cipher.final()]);
  return Buffer.concat([iv, cipher.getAuthTag(), encrypted]).toString('base64url');
}

function unseal(number, value) {
  const bytes = Buffer.from(value, 'base64url');
  const cipher = idCipher(number, bytes.subarray(0, 12), false);
  cipher.setAuthTag(bytes.subarray(12, 28));
  const id = Buffer.concat([cipher.update(bytes.subarray(28)), cipher.final()]).toString();
  if (!/^\d{17,20}$/.test(id)) throw new Error('Invalid message ID.');
  return id;
}

const event = JSON.parse(readFileSync(process.env.GITHUB_EVENT_PATH, 'utf8'));
const hook = (process.env.DISCORD_ISSUES_WEBHOOK || '').trim().replace(/(?:\/github)?\/?$/, '');
if (!/^https:\/\/discord(?:app)?\.com\/api\/(?:v\d+\/)?webhooks\/\d+\/[\w.-]+$/.test(hook)) {
  throw new Error('Check DISCORD_ISSUES_WEBHOOK.');
}

// A manual close has no GitHub closer. Only accept an explicit fix from the
// maintainer who closed it, in this close cycle and within five minutes.
function reportedFix(nodes, close) {
  const login = close.actor?.login;
  if (!login || close.closer || close.stateReason !== 'COMPLETED') return null;
  for (let i = nodes.indexOf(close) - 1; i >= 0; i--) {
    const note = nodes[i];
    if (note.__typename !== 'IssueComment') break; // Previous close or reopen.
    if (note.author?.login !== login) continue;
    if (!['OWNER', 'MEMBER', 'COLLABORATOR'].includes(note.authorAssociation)) return null;
    const age = Date.parse(close.createdAt) - Date.parse(note.createdAt);
    if (!(age >= 0 && age <= 5 * 60_000) ||
        Date.parse(note.lastEditedAt) > Date.parse(close.createdAt)) return null;
    // Read only the latest comment by the closer. Mentions and quoted text do not count.
    const line = note.body.trim().split(/\r?\n/, 1)[0];
    const match = /^fixed (?:in|by) (?:pr|pull request) #([1-9]\d{0,9})(?: \([^#]*\))?[.!]?$/i.exec(line);
    return match ? Number(match[1]) : null;
  }
  return null;
}

async function closingPR(issue, verify = false) {
  const query = `query($number: Int!) {
    repository(owner: "RocketSwapDev", name: "RocketSwap") {
      issue(number: $number) {
        timelineItems(last: 30, itemTypes: [CLOSED_EVENT, REOPENED_EVENT, ISSUE_COMMENT]) {
          nodes {
            __typename
            ... on IssueComment { createdAt lastEditedAt author { login } authorAssociation body }
            ... on ClosedEvent {
              createdAt stateReason actor { login }
              closer { __typename ... on PullRequest { number url merged } }
            }
          }
        }
      }
    }
  }`;
  for (let attempt = 0; attempt < 3; attempt++) {
    if (attempt) await wait(1500 * attempt);
    try {
      const response = await fetch('https://api.github.com/graphql', {
        method: 'POST', redirect: 'error', signal: AbortSignal.timeout(7000),
        headers: { 'Content-Type': 'application/json', Authorization: 'Bearer ' + process.env.GH_TOKEN },
        body: JSON.stringify({ query, variables: { number: issue.number } })
      });
      if (!response.ok) continue;
      const { data, errors } = await response.json();
      if (errors?.length) continue;
      const nodes = data.repository.issue.timelineItems.nodes;
      // Event and webhook timestamps can differ slightly. Ignore earlier close/reopen cycles.
      const delta = node => Math.abs(Date.parse(node.createdAt) - Date.parse(issue.closed_at));
      const nearby = nodes.filter(node => node.__typename === 'ClosedEvent' && delta(node) <= 3000);
      const match = nearby.find(node => delta(node) === 0) || (nearby.length === 1 && nearby[0]);
      if (!match) continue;
      if (match.stateReason !== 'COMPLETED') return null;
      const prefix = 'https://github.com/RocketSwapDev/RocketSwap/pull/';
      const pr = match.closer;
      if (pr) return pr.merged && pr.url === prefix + pr.number ? pr : null;

      const number = reportedFix(nodes, match);
      if (!number) return null;
      const fix = await github('pulls/' + number);
      if (fix.number !== number || fix.html_url !== prefix + number || !fix.merged ||
          !(Date.parse(fix.merged_at) <= Date.parse(match.createdAt))) return null;
      return { number, url: fix.html_url };
    } catch {
      // Retry a transient lookup failure without logging credentials or response bodies.
    }
  }
  if (verify) throw new Error('Could not verify the closure timeline.');
  console.log('::warning::Closure lookup unavailable. Omitting the PR link.');
  return null;
}

function style(action, reason, pr) {
  if (action === 'opened') return ['🔵  Opened', 0x388bfd];
  if (action === 'reopened') return ['🟠  Reopened', 0xf59e0b];
  // Both automatic and maintainer-reported fixes require a verified merged PR.
  if (reason === 'completed' && pr) return ['🟣  Completed in #' + pr.number, 0x8957e5];
  return ['⚪  Closed', 0x94a3b8];
}

function issueCard({ action, issue, sender }, pr = null) {
  const [status, color] = style(action, issue.state_reason, pr);
  const complete = action === 'closed' && issue.state_reason === 'completed' && !!pr;
  const verb = complete ? 'Completed' : { opened: 'Opened', reopened: 'Reopened', closed: 'Closed' }[action];
  const detail = action === 'closed' && !complete
    ? { not_planned: '   ·   Not planned', duplicate: '   ·   Duplicate' }[issue.state_reason] : '';
  const date = action === 'closed' ? issue.closed_at :
    action === 'opened' ? issue.created_at : issue.updated_at;
  const header = [status, 'Issue #' + issue.number];
  const original = issue.title.replace(/\s+/g, ' ').trim();
  let title = original.replace(/^\[Error\]\s*/i, '');
  // Put a diagnostic code in the header once, even if the reporter repeats it.
  const code = title.match(/^\[(RS-[A-Z]\d{2})\]\s*/);
  if (code) {
    header.push(code[1]);
    title = title.slice(code[0].length);
    const suffix = '[' + code[1] + ']';
    if (title.endsWith(suffix)) title = title.slice(0, -suffix.length).trimEnd();
    title = title.replace(/ Retry it; if the issue continues, report this error code\.$/, '');
  }
  title = title.trim() || original || 'View issue';
  if (title.length > 256) title = title.slice(0, 253).replace(/[\uD800-\uDBFF]$/, '') + '…';
  return {
    allowed_mentions: { parse: [] },
    embeds: [{
      color, author: { name: header.join('   ·   '), url: complete ? pr?.url : undefined },
      title, url: issue.html_url,
      description: badges(issue.labels) || undefined,
      footer: { text: verb + ' by ' + sender.login + (detail || ''), icon_url: sender.avatar_url },
      timestamp: date || issue.updated_at
    }]
  };
}

// Inline code keeps names together and prevents Discord from parsing mentions or links.
const colors = [
  ['🔴', 215, 58, 74], ['🟠', 240, 132, 40], ['🟡', 228, 215, 80],
  ['🟢', 0, 134, 114], ['🔵', 0, 117, 202], ['🟣', 133, 76, 207],
  ['🟣', 184, 151, 244], ['🟣', 231, 89, 188], ['⚪', 222, 225, 230], ['⚫', 28, 30, 36]
];

function marker(color) {
  if (!/^[0-9a-f]{6}$/i.test(color)) return '⚪';
  const [r, g, b] = color.match(/../g).map(pair => parseInt(pair, 16));
  const distance = ([, x, y, z]) => (x-r)**2 + (y-g)**2 + (z-b)**2;
  return colors.reduce((a, b) => distance(a) <= distance(b) ? a : b)[0];
}

export function badges(labels = []) {
  const tags = [];
  for (const label of labels) {
    const name = label.name.replace(/[\u0000-\u001f\u202a-\u202e\u2066-\u2069]/g, ' ')
      .replaceAll('`', 'ˋ').trim();
    if (!name) continue;
    const token = '`' + marker(label.color) + ' ' + name + '`';
    if (tags.join('  ').length + token.length > 950) {
      tags.push('+' + (labels.length - tags.length) + ' more');
      break;
    }
    tags.push(token);
  }
  return tags.join('  ');
}

async function discord(path, payload, headers = {}, method = payload ? 'POST' : 'GET', allowMissing = false) {
  for (let attempt = 0; attempt < 3; attempt++) {
    const response = await fetch(hook + path, {
      method,
      headers: { 'Content-Type': 'application/json', ...headers },
      body: payload ? JSON.stringify(payload) : undefined,
      redirect: 'error', signal: AbortSignal.timeout(15000)
    }).catch(() => { throw new Error('Discord request failed. Check delivery before retrying.'); });
    if (response.status === 429 && attempt < 2) {
      const seconds = Number((await response.json()).retry_after);
      if (!(seconds > 0 && seconds <= 20)) throw new Error('Discord rate limit exceeded.');
      await wait(Math.ceil(seconds * 1000) + 250);
      continue;
    }
    if (allowMissing && response.status === 404) return response;
    if (!response.ok) throw new Error('Discord returned HTTP ' + response.status);
    return response;
  }
}

const repo = 'RocketSwapDev/RocketSwap';
const channel = '1578609384152633406';

async function github(path) {
  const res = await fetch('https://api.github.com/repos/' + repo + '/' + path, {
    headers: { Authorization: 'Bearer ' + process.env.GH_TOKEN },
    redirect: 'error', signal: AbortSignal.timeout(15000)
  });
  if (!res.ok) throw new Error('GitHub returned HTTP ' + res.status);
  return res.json();
}

// Fetch live labels to handle several changes delivered out of order.
async function currentLabels(number) {
  const issue = await github('issues/' + number);
  if (issue.number !== number || issue.pull_request || !Array.isArray(issue.labels)) {
    throw new Error('Unexpected issue response.');
  }
  return issue.labels;
}

function updatedEmbed(embed, labels) {
  // Only include writable Discord fields. Preserve the original status, link and timestamp.
  const { title, url, color, author, footer, timestamp, fields, image, thumbnail } = embed;
  const card = {
    title, url, color, timestamp, fields,
    author: author && { name: author.name, url: author.url, icon_url: author.icon_url },
    footer: footer && { text: footer.text, icon_url: footer.icon_url },
    image: image && { url: image.url }, thumbnail: thumbnail && { url: thumbnail.url }
  };
  const tags = badges(labels);
  if (author?.name?.includes('Issue #')) {
    card.description = tags || undefined;
  } else {
    // Legacy GitHub opening notices already use the description for the issue body.
    card.description = embed.description;
    card.fields = (fields || []).filter(f => f.name !== 'GitHub labels');
    if (tags) card.fields.unshift({ name: 'GitHub labels', value: tags, inline: false });
    if (!card.fields.length) delete card.fields;
  }
  return card;
}

async function refreshCard(number, id, labels, dryRun) {
  const path = '/messages/' + id;
  const response = await discord(path, undefined, {}, 'GET', true);
  if (response.status === 404) {
    console.log('Skipped a deleted card for issue #' + number);
    return;
  }
  const msg = await response.json();
  const [old] = msg.embeds;
  if (msg.channel_id !== channel || msg.id !== id || msg.embeds.length !== 1 ||
      old?.url !== 'https://github.com/' + repo + '/issues/' + number) {
    throw new Error('Discord card mismatch for issue #' + number);
  }
  const next = updatedEmbed(old, labels);
  // Discord can add inline: false and reorder field properties when saving legacy cards.
  const sameTags = embed => (embed.description || '') === (next.description || '') &&
    (embed.fields?.length || 0) === (next.fields?.length || 0) &&
    (embed.fields || []).every((field, i) => field.name === next.fields[i].name &&
      field.value === next.fields[i].value && Boolean(field.inline) === Boolean(next.fields[i].inline));
  if (sameTags(old) || dryRun) return;
  const result = await discord(path, { embeds: [next], allowed_mentions: { parse: [] } }, {}, 'PATCH');
  const saved = await result.json();
  const card = saved.embeds[0];
  if (saved.id !== id || !sameTags(card) || card.title !== old.title || card.url !== old.url ||
      card.author?.url !== old.author?.url || card.author?.name !== old.author?.name ||
      card.footer?.text !== old.footer?.text || card.timestamp !== old.timestamp || card.color !== old.color) {
    throw new Error('Check the updated card for issue #' + number);
  }
  console.log('Updated tags on issue #' + number);
}

async function refresh(onlyNumber = null, dryRun = false) {
  const file = await github('contents/cards.json?ref=discord-issue-index');
  const index = JSON.parse(Buffer.from(file.content, 'base64').toString('utf8'));
  const numbers = onlyNumber ? [onlyNumber] : Object.keys(index).map(Number);
  let checked = 0;
  for (const number of numbers) {
    if (!Number.isSafeInteger(number) || number < 1) throw new Error('Invalid issue number.');
    const entries = index[number] || [];
    if (!entries.length) continue; // Older issues may only appear in the historical list.
    const labels = await currentLabels(number);
    const ids = new Set(entries.map(item => unseal(number, item)));
    for (const id of ids) {
      await refreshCard(number, id, labels, dryRun);
      checked++;
    }
  }
  console.log('Checked ' + checked + ' tracked issue cards.');
}

if (process.env.GITHUB_EVENT_NAME === 'workflow_dispatch') {
  const target = await (await discord('')).json();
  if (target.channel_id !== channel || target.guild_id !== '1503609552778825728') {
    throw new Error('Unexpected Discord destination.');
  }
  for (const reason of ['completed', 'not_planned', 'duplicate', null]) {
    const sample = issueCard({ action: 'closed', issue: { number: 1, title: 'Example',
      state_reason: reason }, sender: { login: 'example' } });
    assert.ok(sample.embeds[0].author.name.includes('Closed'));
    assert.ok(sample.embeds[0].footer.text.startsWith('Closed by'));
  }
  const close = { actor: { login: 'maintainer' }, createdAt: '2026-01-01T00:00:01Z', stateReason: 'COMPLETED' };
  const note = { __typename: 'IssueComment', author: close.actor, authorAssociation: 'MEMBER',
    createdAt: close.createdAt, body: 'Fixed in PR #89 (included in the next release).' };
  assert.equal(reportedFix([note, close], close), 89);
  assert.equal(reportedFix([{ ...note, body: 'See PR #89' }, close], close), null);
  assert.equal(reportedFix([{ ...note, author: { login: 'someone-else' } }, close], close), null);
  assert.equal(reportedFix([note, { __typename: 'ReopenedEvent' }, close], close), null);
  const example = { number: 64, title: 'Example', state_reason: 'completed',
    closed_at: '2026-12-20T02:40:36Z', labels: [{name: 'bug', color: 'd73a4a'}] };
  const pr = await closingPR(example, true);
  assert.equal(pr?.number, 92);
  const card = issueCard({ action: 'closed', issue: example, sender: { login: 'example' } }, pr);
  assert.equal(card.embeds[0].author.url, pr.url);
  assert.ok(card.embeds[0].author.name.includes('Completed in #92'));
  assert.equal(card.embeds[0].footer.text, 'Completed by example');
  assert.ok(card.embeds[0].description.includes('bug'));
  assert.equal(updatedEmbed(card.embeds[0], []).description, undefined);
  const dry = event.inputs?.sync_labels !== 'true';
  await refresh(null, dry);
  console.log(dry ? 'Verified closing PR and label sync. No message sent.' : 'Refreshed tracked issue labels.');
} else if (process.env.GITHUB_EVENT_NAME === 'label') {
  // Label renames, color edits, and deletion can touch more than one issue.
  await refresh();
} else if (['labeled', 'unlabeled'].includes(event.action)) {
  await refresh(event.issue.number);
} else if (['opened', 'reopened', 'closed'].includes(event.action)) {
  const pr = event.action === 'closed' && event.issue.state_reason === 'completed'
    ? await closingPR(event.issue) : null;
  const number = event.issue.number;
  if (!Number.isSafeInteger(number) || number < 1) throw new Error('Invalid issue number.');
  // Fail before posting if the encryption key is missing.
  assert.equal(Buffer.from(process.env.DISCORD_ISSUE_INDEX_KEY, 'base64').length, 32);
  try { event.issue.labels = await currentLabels(number); }
  catch { console.log('::warning::Using labels from the original issue event.'); }
  const response = await discord('?wait=true', issueCard(event, pr));
  const receipt = await response.json();
  if (receipt.channel_id !== channel || receipt.embeds[0]?.url !== event.issue.html_url) {
    throw new Error('Check the delivered issue card.');
  }
  appendFileSync(process.env.GITHUB_OUTPUT, 'sealed=' + seal(number, receipt.id) + '\n');
  console.log('Delivered issue #' + number + ' (' + event.action + ')');
} else {
  // Preserve Discord's native handling for unrelated issue activity.
  await discord('/github', event, { 'X-GitHub-Event': 'issues' });
}
