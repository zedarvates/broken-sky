(() => {
  const byId = id => document.getElementById(id);
  const fields = ['plan', 'build', 'config', 'owner'].map(byId);
  const [plan, build, config] = fields;
  const notes = [byId('explore'), byId('feedback')];
  const key = 'broken-sky.qa.v1';
  const cases = [...document.querySelectorAll('details[data-plans]')].map(el => {
    const summary = el.querySelector('summary');
    const title = summary.textContent.trim();
    const expected = el.querySelector('p:last-child').textContent;
    const badge = document.createElement('span');
    badge.className = 'badge';
    summary.append(badge);
    el.append(byId('result').content.cloneNode(true));
    const controls = [...el.querySelectorAll('[data-field]')];
    controls.forEach(control => {
      control.setAttribute('aria-label', el.id + ' ' + control.parentElement.firstChild.textContent);
    });
    const [status, note, severity, priority, ticket] = controls;
    return { el, title, expected, badge, controls, status, note, severity, priority, ticket };
  });

  const format = 'broken-sky-qa/2';
  const allFields = [...fields, ...notes];
  let baseline = null;

  function snapshot() {
    const results = {};
    for (const row of cases) {
      results[row.el.id] = Object.fromEntries(row.controls.map(c => [c.dataset.field, c.value]));
    }
    return { format, ...Object.fromEntries(allFields.map(field => [field.id, field.value])), results };
  }

  function validate(data) {
    // Older runs have no HUD verdict. Never infer one from a movement pass.
    if (data?.format === 'broken-sky-qa/1' && data.results &&
        !Object.hasOwn(data.results, 'HUD-01') && data.plan !== 'view') {
      data.results['HUD-01'] = { status: 'Untested', note: '', severity: '', priority: '', ticket: '' };
      data.format = format;
    }
    if (data?.format !== format || !data.results || Array.isArray(data.results) ||
        Object.keys(data.results).length !== cases.length) throw Error();
    function check(control, value) {
      if (typeof value !== 'string' || (control.tagName === 'INPUT' && /[\r\n]/.test(value)) ||
          (control.maxLength > 0 && value.length > control.maxLength) ||
          (control.options && ![...control.options].some(o => o.value === value))) throw Error();
    }
    for (const field of allFields) check(field, data[field.id]);
    for (const row of cases) {
      const result = data.results[row.el.id];
      for (const c of row.controls) check(c, result[c.dataset.field]);
      if (!row.el.dataset.plans.split(' ').includes(data.plan) && result.status !== 'Untested') throw Error();
    }
    return data;
  }

  function applyCampaign(data) {
    for (const field of allFields) field.value = data[field.id];
    for (const row of cases) {
      for (const c of row.controls) c.value = data.results[row.el.id][c.dataset.field];
    }
  }

  function comparable(previous, current) {
    return previous.plan === current.plan && current.config.trim() &&
      previous.config.trim() === current.config.trim() && previous.build.trim() &&
      current.build.trim() && previous.build.trim() !== current.build.trim();
  }

  function restore() {
    try {
      const draft = JSON.parse(sessionStorage.getItem(key));
      if (!draft) return;
      // Preserve drafts made before campaign files were introduced.
      validate({ format: 'broken-sky-qa/1', ...draft });
      applyCampaign(draft);
      if (draft.baseline && comparable(validate(draft.baseline), draft)) baseline = draft.baseline;
    } catch { /* The campaign also works with storage disabled. */ }
  }

  function storeDraft() {
    try {
      sessionStorage.setItem(key, JSON.stringify({ ...snapshot(), baseline }));
      byId('storage').textContent = 'Draft saved in this tab. Save a campaign file before closing or starting over. Use evidence IDs only.';
    } catch {
      byId('storage').textContent = 'Tab storage unavailable. Save a campaign file before leaving this page. Keep private data out.';
    }
  }

  function compareResults() {
    byId('comparison').hidden = byId('detach').hidden = !baseline;
    if (!baseline) return;
    let regressions = 0, recovered = 0, pending = 0;
    const differences = byId('differences');
    differences.replaceChildren();
    byId('reference').textContent = 'Reference build · ' + baseline.build;
    for (const row of cases) {
      if (row.el.dataset.state === 'outside') continue;
      const previous = baseline.results[row.el.id];
      const before = previous.status === 'Pass' && !previous.note.trim() ? 'Incomplete' : previous.status;
      const after = row.status.value === 'Pass' && !row.note.value.trim() ? 'Incomplete' : row.status.value;
      if (['Blocked', 'Untested', 'Incomplete'].includes(after)) pending++;
      if (before === after) continue;
      let label = '';
      if (before === 'Pass' && after === 'Fail') {
        regressions++;
        label = ' · possible regression';
      } else if (before === 'Fail' && after === 'Pass') {
        recovered++;
        label = ' · retest passed';
      }
      const item = document.createElement('li');
      const link = document.createElement('a');
      link.href = '#' + row.el.id;
      link.textContent = row.el.id;
      item.append(link, ' · ' + before + ' → ' + after + label);
      differences.append(item);
    }
    byId('changes').textContent = [
      regressions + (regressions === 1 ? ' possible regression' : ' possible regressions'),
      recovered + (recovered === 1 ? ' passed retest' : ' passed retests'),
      pending + ' awaiting results'
    ].join(' · ');
  }

  function pickFile(mode) {
    const input = byId('file');
    input.value = '';
    input.onchange = async () => {
      const file = input.files[0];
      if (!file) return;
      const notice = byId('notice');
      let saved;
      try {
        if (file.size > 2 * 1024 * 1024) throw Error();
        saved = validate(JSON.parse(await file.text()));
      } catch {
        notice.textContent = 'Invalid or incompatible campaign file (2 MiB maximum). Draft unchanged.';
        return;
      }
      if (mode === 'resume') {
        if (!confirm('Replace this draft with the saved campaign? Unsaved edits will be lost.')) return;
        baseline = null;
        applyCampaign(saved);
        openFirstCase();
        notice.textContent = 'Campaign restored. Review the evidence before relying on its results.';
      } else {
        if (!comparable(saved, snapshot())) {
          notice.textContent = 'Use the same plan and configuration, with two distinct build IDs. Draft unchanged.';
          return;
        }
        baseline = saved;
        notice.textContent = '';
      }
      update();
    };
    input.click();
  }

  function update() {
    let total = 0, missing = 0, started = !!baseline || notes.some(field => field.value.trim());
    const counts = { Pass: 0, Fail: 0, Blocked: 0, Untested: 0 };
    for (const row of cases) {
      const { el, status, note, severity, priority, ticket, badge } = row;
      const active = el.dataset.plans.split(' ').includes(plan.value);
      const state = status.value;
      const issue = state === 'Fail' || state === 'Blocked';
      const incomplete = state !== 'Untested' && (!note.value.trim() ||
        (issue && !ticket.value.trim()) || (state === 'Fail' && (!severity.value || !priority.value)));
      el.querySelector('.record').hidden = !active;
      el.querySelector('.issue').hidden = !issue;
      el.dataset.state = !active ? 'outside' : incomplete ? 'incomplete' : state;
      badge.textContent = !active ? 'Outside plan' : state + (incomplete ? ' · incomplete' : '');
      if (!active) continue;
      total++;
      if (state !== 'Untested' || note.value.trim() || ticket.value.trim()) started = true;
      if (incomplete) missing++;
      if (!(state === 'Pass' && incomplete)) counts[state]++;
    }
    plan.disabled = started;
    for (const field of [build, config]) {
      field.readOnly = started && !!field.value.trim() && document.activeElement !== field;
    }
    const hold = counts.Fail || counts.Blocked;
    const pending = counts.Untested || missing || fields.some(f => !f.value.trim());
    byId('verdict').textContent = hold ? 'Hold' : pending ? 'Incomplete' : 'Ready for review';
    byId('counts').textContent = [
      counts.Pass + ' / ' + total + ' passed', counts.Fail + ' failed',
      counts.Blocked + ' blocked', counts.Untested + ' untested', missing + ' incomplete records'
    ].join(' · ');
    byId('progress').max = total;
    byId('progress').value = counts.Pass;
    compareResults();
    storeDraft();
  }

  function download() {
    const lines = ['# Broken Sky QA', new Date().toISOString(), plan.selectedOptions[0].textContent,
      'Build: ' + build.value, 'Configuration: ' + config.value, 'Scope and owner: ' + owner.value,
      '', byId('verdict').textContent + ' — ' + byId('counts').textContent,
      'Recorded by the tester. Release approval is separate.', ''];
    const excluded = [];
    for (const row of cases) {
      if (row.el.dataset.state === 'outside') {
        excluded.push(row.el.id);
        continue;
      }
      lines.push('## ' + row.title, row.badge.textContent, row.el.querySelector('p').textContent,
        row.expected, 'Observed / evidence: ' + row.note.value);
      if (['Fail', 'Blocked'].includes(row.status.value)) {
        lines.push('Severity: ' + row.severity.value, 'Priority: ' + row.priority.value,
          'Bug / blocker: ' + row.ticket.value);
      }
      lines.push('');
    }
    lines.push('Outside plan: ' + excluded.join(', '), '', '## Exploratory session', notes[0].value,
      '', '## Playtest feedback', notes[1].value, '', 'Reviewer / decision / remaining risks: pending');
    if (baseline) {
      lines.push('', '## Comparison', byId('reference').textContent, byId('changes').textContent,
        ...[...byId('differences').children].map(li => '- ' + li.textContent));
    }
    saveFile(lines.join('\n'), 'text/markdown', 'md');
  }

  function saveFile(content, type, extension) {
    const blob = new Blob([content], {type: type + ';charset=utf-8'});
    if (extension === 'json' && blob.size > 2 * 1024 * 1024) {
      byId('notice').textContent = 'Campaign exceeds 2 MiB. Shorten notes or export Markdown.';
      return;
    }
    const link = document.createElement('a');
    link.href = URL.createObjectURL(blob);
    link.download = 'broken-sky-qa-' + plan.value + '-' + Date.now() + '.' + extension;
    link.click();
    setTimeout(() => URL.revokeObjectURL(link.href), 30000);
  }

  function openFirstCase() {
    const first = cases.find(row => row.el.dataset.plans.split(' ').includes(plan.value));
    for (const row of cases) row.el.open = row === first;
  }

  byId('reset').addEventListener('click', () => {
    if (!confirm('Clear this draft? Download the report first to keep the results.')) return;
    baseline = null;
    byId('notice').textContent = '';
    for (const field of [...allFields, ...cases.flatMap(row => row.controls)]) {
      if (field.tagName === 'SELECT') field.selectedIndex = 0;
      else field.value = '';
    }
    update();
    openFirstCase();
    plan.focus();
  });
  byId('export').addEventListener('click', download);
  byId('archive').addEventListener('click', () => {
    saveFile(JSON.stringify({ ...snapshot(), savedAt: new Date().toISOString() }, null, 2), 'application/json', 'json');
  });
  for (const action of ['resume', 'compare']) {
    byId(action).addEventListener('click', () => pickFile(action));
  }
  byId('detach').addEventListener('click', () => {
    baseline = null;
    byId('notice').textContent = '';
    update();
  });
  restore();
  update();
  if (!location.hash) openFirstCase();
  document.querySelector('.article').addEventListener('input', update);
  for (const field of [build, config]) field.addEventListener('blur', update);
  plan.addEventListener('change', openFirstCase);
  byId('sheet').hidden = false;
  byId('observations').hidden = false;
})();
