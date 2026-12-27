// UI text only. Never write translated labels to the plan, profiles or service.
(() => {
  const messages = {
  "La Caldeira des Trois Sceaux": "Caldeira of the Three Seals",
  "Broken Sky　 /　 Long Look　 ·　 Édition Boss　 ·　 836 cases": "Broken Sky　 /　 Long Look　 ·　 Boss edition　 ·　 836 tiles",
  "▲ Entrée　 ◆ Sceaux　 ✹ Gardien　 ◎ Sortie": "▲ Entrance　 ◆ Seals　 ✹ Guardian　 ◎ Exit",
  "Parvis de la Caldeira": "Caldeira courtyard",
  "Entrer en solo": "Play solo",
  "ᛟ": "ᛟ",
  "Pierre de rencontre": "Meeting stone",
  "ᛞ": "ᛞ",
  "Pierre des scores": "Score stone",
  "Créer un groupe": "Create group",
  "Rejoindre": "Join",
  "Franchir le portail": "Enter portal",
  "Quitter": "Leave",
  "Meilleurs temps": "Best times",
  "Administration": "Administration",
  "Déverrouiller": "Unlock",
  "Boss et mini-boss": "Bosses and mini-bosses",
  "Verrouiller": "Lock",
  "Instance et positions": "Instance and positions",
  "Déplacer sur la carte": "Move on map",
  "Aucun marqueur": "No marker",
  "Annuler les modifications": "Discard changes",
  "Les changements concernent les prochains départs. Le classement repart à zéro.": "Changes apply to new runs and reset the leaderboard.",
  "Places": "Slots",
  "Minutes": "Minutes",
  "Classement et récompense locale": "Leaderboard and local reward",
  "Pénalités (%)": "Penalties (%)",
  "Top": "Top",
  "Points de victoire": "Victory points",
  "Les points sont affichés à la victoire, sans écriture sur le personnage. Le poids agit sur le classement. Les ripostes consomment toujours le temps de jeu.": "Points appear on victory and do not change the character. The multiplier affects ranking. Counterattacks always consume time.",
  "Importer un plan JSON à la place du brouillon": "Replace the draft with a JSON map",
  "Appliquer la révision": "Apply revision",
  "Historique local": "Local history",
  "Restaurer": "Restore",
  "Ultimate Odycer": "Ultimate Odycer",
  "Exporter le plan": "Export map",
  "Annuler": "Cancel",
  "Confirmer": "Confirm",
  "Code du groupe": "Group code",
  "Code du terminal": "Terminal code",
  "Atelier des boss · Caldeira XL": "Boss workshop · Caldeira XL",
  "Broken Sky　 /　 Caldeira XL": "Broken Sky　 /　 Caldeira XL",
  "Atelier des boss": "Boss workshop",
  "Nom de la rencontre": "Encounter name",
  "Phases": "Phases",
  "＋ Phase": "＋ Phase",
  "Commencez à 100 % des PV et diminuez les seuils. Les capacités se répètent dans l’ordre affiché. À 25 % ou moins, la phase déclenche la rage (×1,5).": "Start at 100% HP and lower the thresholds. Abilities repeat in the order shown. A phase at 25% or below triggers rage (×1.5).",
  "Simulation locale": "Local simulation",
  "Frapper": "Strike",
  "Recommencer": "Restart",
  "La simulation suppose que chaque impact touche un joueur. Dans le donjon, sortez des cases orange avant la frappe. Chaque renfort absorbe une frappe. Une riposte retire du temps disponible et ajoute la même durée au score.": "The simulation assumes every impact hits a player. In the dungeon, leave the orange tiles before impact. Each reinforcement absorbs one hit. A counterattack costs time and adds that duration to your score.",
  "Exporter ce boss · UO": "Export this boss · UO",
  "Les zones et leurs délais sont conservés dans les 4 profils locaux uniquement. Le fichier BossTemplate contient les statistiques, les phases, les capacités et les renforts. Le registre UO accepte trois phases normales et une rage finale. Il ne joue pas encore les séquences et ne matérialise pas les renforts. Les six phases et le chronomètre sont propres au prototype.": "Attack areas and timing stay in the four local profiles. BossTemplate includes stats, phases, abilities and reinforcements. The UO registry supports three normal phases and a final rage phase. It does not yet play sequences or spawn reinforcements. Six phases and the timer are specific to this prototype.",
  "Exporter les 4 profils": "Export all 4 profiles",
  "Importer un JSON": "Import JSON",
  "Appliquer aux prochains groupes": "Apply to new groups",
  "Retour au donjon": "Back to dungeon",
  "Les essais restent dans cet onglet. Exportez vos profils avant de fermer.": "Tests stay in this tab. Export profiles before closing.",
  "◆ Boss": "◆ Boss",
  "■ Impact": "■ Impact",
  "Disposition": "Layout",
  "Cliquez pour placer la forme.": "Click to place the shape.",
  "Glissez en mode pinceau": "Drag in brush mode",
  "pour ajouter ou effacer.": "to draw or erase.",
  "Disque": "Disk",
  "Anneau": "Ring",
  "Cône": "Cone",
  "Ligne": "Line",
  "Croix": "Cross",
  "Pinceau libre": "Freehand brush",
  "↻ 90°": "↻ 90°",
  "Effacer": "Clear",
  "Portée ·": "Range ·",
  "cases": "tiles",
  "Alerte (s)": "Warning (s)",
  "Impacts": "Impacts",
  "Intervalle (s)": "Interval (s)",
  "▶ Tester": "▶ Preview",
  "Riposte immédiate": "Immediate counterattack",
  "Garder dans le brouillon": "Keep in draft",
  "Zone de frappe sur le plan": "Attack area on the map",
  "Forme": "Shape",
  "Cliquez sur une salle pour vous y rendre ou utilisez les flèches. Les points indiquent le trajet.": "Click a room to move there or use the arrow keys. Dots show your route.",
  "Trois mini-boss protègent les sceaux. Chaque riposte coûte du temps.": "Three mini-bosses guard the seals. Each counterattack costs time.",
  "Trois sceaux à éveiller. Trois coups pour briser la carapace du gardien. Trouvez le chemin le plus rapide.": "Activate three seals. Hit the guardian three times to break its shell. Find the fastest route.",
  "Administrateur · 15 min": "Administrator · 15 min",
  "GM · rencontres uniquement · 15 min": "GM · encounters only · 15 min",
  "Nouvelle version disponible. Annulez les modifications pour actualiser.": "New revision available. Discard changes to refresh.",
  "Synchronisation en cours. Réessayez.": "Sync in progress. Try again.",
  "Choisissez une case libre du sol.": "Choose an empty floor tile.",
  "Créer une révision depuis cette sauvegarde et remettre les scores à zéro ?": "Create a revision from this backup and reset scores?",
  "Appliquer aux prochains départs et remettre les scores à zéro ?": "Apply to new runs and reset scores?",
  "Atelier hors ligne": "Offline workshop",
  "Solo classique sans réglages. Pour affronter les boss, lancez caldera.py.": "Classic solo mode uses fixed settings. Run caldera.py to fight bosses.",
  "Partagez le code avec un autre onglet ou partez seul.": "Share the code with another tab or start solo.",
  "Temps écoulé": "Time is up",
  "Autorisation WebAdmin indisponible ou refusée": "WebAdmin authorization unavailable or denied",
  "Accès refusé": "Access denied",
  "Session expirée": "Session expired",
  "Révision périmée, rechargez": "Outdated revision. Reload the page.",
  "Quittez votre groupe": "Leave your group first",
  "Code inconnu": "Unknown code",
  "Groupe fermé": "Group closed",
  "Départ impossible": "Cannot start this run",
  "Instance fermée": "Instance closed",
  "Pas impossible": "Cannot move there",
  "Révision non enregistrée": "Revision not saved",
  "Requête invalide": "Invalid request",
  "Plan incompatible": "Incompatible map",
  "Zone inaccessible": "Unreachable area",
  "Profil incompatible": "Incompatible profile",
  "Profil invalide": "Invalid profile",
  "UO accepte trois phases normales et une rage finale. Exportez les 4 profils pour conserver ce réglage local.": "UO supports three normal phases and a final rage phase. Export all four profiles to keep this local setting.",
  "Zone invalide": "Invalid area",
  "Vérifiez les durées et le nombre d’impacts.": "Check timing and impact count.",
  "Dessinez au moins une case sur le sol.": "Draw at least one tile on the floor.",
  "Terminé": "Complete",
  "Seuils décroissants depuis 100 % requis": "Thresholds must decrease from 100%",
  "Identifiant inconnu": "Unknown ID",
  "Ouest · Mini-boss": "West · Mini-boss",
  "Centre · Mini-boss": "Centre · Mini-boss",
  "Est · Mini-boss": "East · Mini-boss",
  "Nord · Boss": "North · Boss",
  "PV de base": "Base HP",
  "PV / niveau": "HP / level",
  "Attaque": "Attack",
  "Défense": "Defence",
  "PV ≤": "HP ≤",
  "Seuil": "Threshold",
  "% · Renforts": "% · Reinforcements",
  "Renforts": "Reinforcements",
  "Rage forcée": "Force rage",
  "Retirer la phase": "Remove phase",
  "Capacité": "Ability",
  "Monter": "Move up",
  "Retirer": "Remove",
  "＋ Capacité": "＋ Ability",
  "＋ Zone et rythme": "＋ Area and timing",
  "Six phases maximum, seuil minimal 1 %": "Up to six phases, minimum threshold 1%",
  "Profils importés dans le brouillon": "Profiles imported into draft",
  "Appliquer les quatre profils et réinitialiser le classement local ?": "Apply all four profiles and reset the local leaderboard?",
  "Révision appliquée aux prochains groupes": "Revision applied to new groups",
  "Brouillon hors ligne": "Offline draft",
  "Les parties en cours gardent leur réglage. La configuration est conservée localement.": "Active runs keep their settings. The configuration is saved locally.",
  "Déverrouillez la pierre des scores dans le donjon.": "Unlock the score stone in the dungeon.",
  "Gardien du Cœur creux": "Hollow Heart Guardian",
  "Silex des Scories": "Cinder Flint",
  "Veilleur du Brasier": "Brazier Watcher",
  "Matriarche de la Fournaise": "Furnace Matriarch",
  "griffure": "Claw",
  "charge": "Charge",
  "rugissement sonore": "Sonic roar",
  "charge double": "Double charge",
  "frenesie sanguinaire": "Blood frenzy",
  "coup de fleau": "Flail strike",
  "malediction mineure": "Lesser curse",
  "malediction majeure": "Greater curse",
  "colere du gardien": "Guardian’s wrath"
}
  const key = 'brokenSky.language'
  let lang = 'en'
  try { if (localStorage.getItem(key) === 'fr') lang = 'fr' } catch {}
  const original = new WeakMap()
  const terms = {
    'Niv. ': 'Lv. ', 'Veilleur ': 'Watcher ', '1 à ': '1 to ', ' joueurs': ' players',
    'Sceaux ': 'Seals ', 'Gardien ': 'Guardian ', 'Entrée (': 'Entrance (', 'Sortie (':'Exit (',
    'Le gardien est vaincu. Rejoignez la sortie au nord.':'Guardian defeated. Head north to the exit.',
    'Activez les trois losanges dans l’ordre de votre choix.':'Activate all three diamonds in any order.',
    'Éloignez-vous de quatre cases pour recharger.':'Move four tiles away to recharge.',
    'Touchez le gardien pour briser son armure.':'Touch the guardian to break its armour.',
    'Rejoignez la sortie.':'Head to the exit.', 'Battez les mini-boss.':'Defeat the mini-bosses.',
    'Affrontez le gardien.':'Face the guardian.', 'Reculez de 4 cases entre deux coups.':'Move back 4 tiles between hits.',
    'Temps consommé par les ripostes ':'Time lost to counterattacks ', 'Temps classé ':'Ranked time ',
    ' points locaux':' local points', ' dans ':' in ', ' touché(s)':' hit(s)', 'esquive':'dodged',
    'Trois sceaux requis':'Three seals required', 'Esquivez la zone avant de frapper à nouveau.':'Dodge the area before striking again.',
    'Reculez de quatre cases avant de revenir.':'Move four tiles away before returning.',
    'Sortez de la zone !':'Leave the area!', 'vaincu':'defeated', ' PV':' HP', ' renfort(s)':' reinforcement(s)',
    'Origine':'Original', 'Restauration V':'Restored V', ' enregistrée':' saved',
    'Brouillon modifié en ':'Draft updated at ', 'Les mini-boss sont affectés de gauche à droite.':'Mini-bosses are assigned left to right.',
    'Administration locale · V':'Local administration · V', ' / Attaque ':' / Attack ',
    ' cases · Dernier impact à ':' tiles · Final impact at ', 'Le sol hors zone permet d’esquiver.':'Step outside the area to dodge.',
    ' cases · ':' tiles · ', 'Alerte · ':'Warning · ', ' hors limites':' out of range',
    'Niveau ':'Level ', ' dégâts par frappe. Malus en secondes = attaque × coefficient / 100, avant rage.':' damage per strike. Penalty in seconds = attack × multiplier / 100 before rage.',
    'Victoire':'Victory', ' impact(s) après ':' impact(s) after ', 'Zone hors du sol · ':'Area outside the floor · '
  }
  const phrases=Object.entries(terms).sort((a,b)=>b[0].length-a[0].length)
  function english(text, parent) {
    const k=text.trim()
    if(parent.closest('#title,#tabs button') && parent.tagName!=='SMALL') return text.replace(k,()=>window.calderaDisplayName(k))
    if(Object.hasOwn(messages,k)) return text.replace(k,()=>messages[k])
    if(!parent.closest('#mission,#meta,#info,#scores,#target,#versions,#hint,#error,#msg,#zonePhase,#zoneInfo,#clock,#sim,#trace,#status,#rules,#phases')) return text
    let value=text
    for(const [a,b] of phrases) value=value.replaceAll(a,b)
    for(const name of ['Silex des Scories','Veilleur du Brasier','Matriarche de la Fournaise','Gardien du Cœur creux']){
      value=value.replaceAll(name,messages[name]).replaceAll(name.replace('Gardien ','Guardian ').replace('Veilleur ','Watcher '),messages[name])
    }
    for(const skill of ['griffure','charge double','charge','rugissement sonore','frenesie sanguinaire','coup de fleau','malediction mineure','malediction majeure','colere du gardien']){
      for(const form of [skill,skill.replaceAll(' ','_')]) value=value.replace(new RegExp('\\b'+form+'\\b','g'),messages[skill])
    }
    return value
  }
  // The editable display name is a view of the profile. Never translate stored data.
  window.calderaDisplayName = name => lang==='en' && ['Silex des Scories','Veilleur du Brasier','Matriarche de la Fournaise','Gardien du Cœur creux'].includes(name) ? messages[name] : name
  function paint(node) {
    if(node.nodeType===Node.TEXT_NODE) {
      const parent=node.parentElement
      if(!parent || parent.closest('script,style,textarea,.language') || !node.data.trim()) return
      const old=original.get(node)
      const source=old && old.shown===node.data ? old.source : node.data
      const shown=lang==='fr'?source:english(source,parent)
      original.set(node,{source,shown})
      if(node.data!==shown)node.data=shown
      return
    }
    if(node.nodeType!==Node.ELEMENT_NODE || node.matches('script,style,.language'))return
    for(const attr of ['aria-label','placeholder']){
      if(!node.hasAttribute(attr))continue
      const backup='data-fr-'+attr
      if(!node.hasAttribute(backup))node.setAttribute(backup,node.getAttribute(attr))
      const source=node.getAttribute(backup)
      node.setAttribute(attr,lang==='fr'?source:messages[source]||source)
    }
    for(const child of node.childNodes)paint(child)
  }
  const menu=document.createElement('div')
  menu.className='language'
  menu.innerHTML='<button type="button" lang="en">English</button> <button type="button" lang="fr">Français</button>'
  const choices=menu.querySelectorAll('button[lang]')
  const guide=document.createElement('button')
  guide.type='button'
  guide.id='guide-open'
  guide.hidden=true
  guide.setAttribute('aria-haspopup','dialog')
  menu.prepend(guide)
  document.querySelector('main header').append(menu)
  function apply(){
    document.documentElement.lang=lang
    paint(document.documentElement)
    guide.textContent=lang==='fr'?'Avant / après':'Before & after'
    for(const button of choices)button.setAttribute('aria-pressed',String(button.lang===lang))
  }
  for(const button of choices)button.onclick=()=>{
    lang=button.lang
    try {localStorage.setItem(key,lang)}catch{}
    apply()
    if(document.getElementById("name")) document.getElementById("name").value=window.calderaDisplayName(current().name)
  }
  apply()
  new MutationObserver(records=>{
    for(const record of records) {
      if(record.type==='characterData')paint(record.target)
      else for(const child of record.addedNodes)paint(child)
    }
  }).observe(document.body,{subtree:true,childList:true,characterData:true})
})()
