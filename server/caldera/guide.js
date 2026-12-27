// Read-only examples. The guide never reads the current session, plan or draft.
(() => {
  const open = document.getElementById('guide-open')
  const dialog = document.createElement('dialog')
  dialog.id = 'guide'
  dialog.setAttribute('aria-labelledby', 'guide-title')
  dialog.innerHTML = `
    <div class="guide-row"><small id="guide-source"></small><button id="guide-close" autofocus></button></div>
    <div id="guide-pages" class="guide-row"></div>
    <h2 id="guide-title"></h2>
    <p id="guide-note"></p>
    <div id="guide-shots"></div>
    <p id="guide-missing" hidden></p>
    <div class="guide-row">
      <button id="guide-motion"></button>
      <button id="guide-copy"></button>
      <span role="status"></span>
    </div>
    <details><summary></summary><textarea readonly rows="4"></textarea></details>`
  document.body.append(dialog)
  const find = selector => dialog.querySelector(selector)
  const text = (en, fr) => document.documentElement.lang === 'fr' ? fr : en

  function examples() {
    return {
      gate: {
        tab: text('Score stone', 'Pierre des scores'),
        title: text('Open the workshop at Long Look', 'Ouvrir l’atelier à Long Look'),
        note: text('In a development build, approach the score stone and press F8. Use the meeting stone to form a group or the score stone to view times and access administration.',
          'Dans une version de développement, approchez de la pierre des scores et appuyez sur F8. La pierre de rencontre sert à former un groupe. Celle des scores donne accès aux temps et à l’administration.'),
        shots: ['gatea', 'gateb'],
        labels: [text('Base game', 'Jeu de base'), text('Addon enabled · F8', 'Addon activé · F8')],
        task: text('Connect the score stone to the authenticated Ultimate Odycer character. Verify admission on the server and revoke access on disconnect. Test two heroes, including one denied staff access. Compare F8 in both clients.',
          'Relie la pierre des scores au personnage authentifié par Ultimate Odycer. Vérifie l’admission côté serveur et révoque l’accès à la déconnexion. Teste deux héros dont un sans accès administratif. Compare F8 sur les deux clients.')
      },
      instance: {
        tab: 'Instance',
        title: text('Move the guardian six tiles east', 'Déplacer le gardien de six cases vers l’est'),
        note: text('As admin, select the guardian and click a free floor tile in the north room. The orange star moves. In this example the next group also gets three slots and 20 minutes.',
          'En tant qu’admin, sélectionnez le gardien et cliquez sur une case libre de la salle nord. L’étoile orange se déplace. Dans cet exemple, le groupe suivant dispose aussi de trois places et de 20 minutes.'),
        shots: ['instance1-instance', 'instance2-instance'],
        labels: ['V1  ·  (23, 7)', 'V2  ·  (29, 7)'],
        task: text('Use the Ultimate Odycer dungeon catalogue and loader. Validate the guardian move from (23, 7) to (29, 7) on the server. Reject blocked tiles and stale writes. Start two groups across the change and check that each retains its own map, capacity and timer.',
          'Utilise le catalogue et le chargeur de donjons Ultimate Odycer. Valide côté serveur le déplacement du gardien de (23, 7) à (29, 7). Refuse les cases bloquées et les révisions périmées. Lance deux groupes avant et après le changement et vérifie que chacun garde son plan, sa capacité et sa durée.')
      },
      boss: {
        tab: text('Guardian', 'Gardien'),
        title: text('Give the guardian 56% more health', 'Augmenter les PV du gardien de 56 %'),
        note: text('A GM or admin can edit Base HP in the boss workshop. In this simulation, reloading confirms 780 HP for new groups. Groups already inside keep 500 HP.',
          'Un GM ou un admin peut modifier les PV de base dans l’atelier des boss. Dans cette simulation, le rechargement confirme 780 PV pour les prochains groupes. Les groupes déjà entrés gardent 500 PV.'),
        shots: ['boss2-boss', 'boss3-boss'],
        labels: [text('V2  ·  500 HP', 'V2  ·  500 PV'), text('V3  ·  780 HP', 'V3  ·  780 PV')],
        task: text('Connect the guardian to the Ultimate Odycer BossTemplate loader. Check GM permissions server-side. Start one group at 500 HP and a second after publishing 780 HP. Verify both values on the server and in Unreal after reconnect. Keep local area patterns separate.',
          'Relie le gardien au chargeur BossTemplate d’Ultimate Odycer. Vérifie les droits GM côté serveur. Lance un groupe à 500 PV puis un autre après passage à 780 PV. Vérifie les deux valeurs côté serveur et dans Unreal après reconnexion. Garde les zones locales séparées.')
      },
      retour: {
        tab: text('Restore', 'Restauration'),
        title: text('Restore V1 as a new revision', 'Restaurer V1 dans une nouvelle révision'),
        note: text('Only an admin can restore a revision. The settings shown for V2 also applied to V3. Restoring V1 creates V4, resets the local leaderboard and returns the guardian to 500 HP.',
          'Seul un admin peut restaurer une révision. Les réglages de V2 étaient encore actifs en V3. Restaurer V1 crée V4, remet le classement local à zéro et ramène le gardien à 500 PV.'),
        shots: ['instance2-retour', 'instance4-retour'],
        labels: [text('V2  ·  3 slots, 20 min', 'V2  ·  3 places, 20 min'), text('V4  ·  5 slots, 15 min', 'V4  ·  5 places, 15 min')],
        task: text('Implement admin-only revision restore in the Ultimate Odycer instance service. Reject a GM and a stale request. Restore V1 as V4 and verify identical configuration hashes after restart. Check that running groups keep their original revision.',
          'Réserve la restauration aux admins du service d’instances Ultimate Odycer. Refuse un GM et une demande périmée. Restaure V1 en V4 et compare les empreintes des configurations après redémarrage. Vérifie que les groupes en cours conservent leur révision.')
      }
    }
  }

  const shots = find('#guide-shots')
  const motion = find('#guide-motion')
  const missing = find('#guide-missing')
  const prompt = find('textarea')
  const status = find('[role=status]')

  function show(key, example) {
    for (const button of find('#guide-pages').children)
      button.setAttribute('aria-pressed', String(button.dataset.page === key))
    find('#guide-source').textContent = 'Caldeira XL   /   ' + (key === 'gate'
      ? text('Unreal 5.9 archive', 'Archive Unreal 5.9')
      : text('Local simulation · Example', 'Simulation locale · Exemple'))
    find('#guide-title').textContent = example.title
    find('#guide-note').textContent = example.note
    status.textContent = ''
    find('details').open = false
    prompt.value = 'Broken Sky · ' + text('Read', 'Lis') + ' AGENTS.md, docs/CALDEIRA_UNREAL.md. ' +
      example.task + text(' Use isolated tests, capture before and after, and do not deploy.',
        ' Utilise des tests isolés, conserve les captures avant et après et ne déploie rien.')

    function render(animated) {
      shots.replaceChildren()
      shots.classList.toggle('animated', animated)
      missing.hidden = true
      motion.hidden = false
      motion.textContent = animated ? text('Side by side', 'Côte à côte') : text('Play comparison', 'Animer la comparaison')
      motion.onclick = () => render(!animated)
      const files = animated ? [key + '.webp'] : example.shots.map(name => name + '.png')
      files.forEach((file, i) => {
        const figure = document.createElement('figure')
        const label = document.createElement('figcaption')
        const img = new Image()
        label.textContent = animated ? example.labels.join('  →  ') : example.labels[i]
        img.alt = label.textContent
        img.onerror = () => {
          if (!shots.contains(img)) return
          if (animated) render(false)
          else for (const image of shots.querySelectorAll('img')) image.remove()
          motion.hidden = true
          missing.hidden = false
        }
        figure.append(label, img)
        shots.append(figure)
        img.src = 'guide-media/' + file
      })
    }
    render(false)
  }

  find('#guide-close').onclick = () => dialog.close()
  dialog.onclose = () => shots.replaceChildren()
  find('#guide-copy').onclick = async () => {
    const value = prompt.value
    try {
      await navigator.clipboard.writeText(value)
      if (value === prompt.value) status.textContent = text('Copied', 'Copié')
    } catch {
      if (!dialog.open || value !== prompt.value) return
      find('details').open = true
      prompt.select()
      status.textContent = text('Press Ctrl+C', 'Appuyez sur Ctrl+C')
    }
  }
  open.hidden = false
  open.onclick = () => {
    find('#guide-close').textContent = text('Close', 'Fermer')
    find('#guide-copy').textContent = text('Copy prompt', 'Copier le prompt')
    find('summary').textContent = text('Next step for Ultimate Odycer', 'Prochaine étape pour Ultimate Odycer')
    prompt.setAttribute('aria-label', text('Integration prompt', 'Prompt d’intégration'))
    missing.textContent = text('Local comparison media unavailable.', 'Captures locales indisponibles.')
    const pages = examples()
    const tabs = find('#guide-pages')
    tabs.replaceChildren()
    for (const [key, example] of Object.entries(pages)) {
      const button = document.createElement('button')
      button.dataset.page = key
      button.textContent = example.tab
      button.onclick = () => show(key, example)
      tabs.append(button)
    }
    const start = document.getElementById('stats') ? 'boss' : 'gate'
    show(start, pages[start])
    dialog.showModal()
    dialog.scrollTop = 0
  }
})()
