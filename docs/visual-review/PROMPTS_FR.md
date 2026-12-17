# Prompts prêts à copier dans un agent ouvert sur Broken Sky

## Suivi permanent des modifications

```text
Dans Broken Sky, lis AGENTS.md et docs/visual-review/GUIDE.md. Avant de modifier une fonction visible, identifie la version de référence et conserve les captures originales, le journal et les paramètres de reproduction. Respecte les permissions du projet. Après chaque étape visible, rejoue le même scénario avec la même caméra, la même heure, la même résolution et le même état joueur. Compare chaque vue à la base avec review.py dans un nouveau dossier. Livre le côte à côte, le WebP animé si les pixels changent, les sources et une fiche expliquant le bénéfice, les défauts et ce qui reste à tester. Inspecte chaque image. Pour le réseau, vérifie les deux clients et distingue ce que le serveur confirme de ce que le client prédit. Pour une évolution sans effet visible, fournis les tests pertinents. Si une capture manque, indique pourquoi et donne la commande exacte pour la refaire. Ne substitue jamais une archive à une capture du changement. Documente les capacités serveur encore inexploitées avec un prompt autonome par idée. Ne publie rien.
```

## 1 · Comprendre un refus de quête

```text
Dans Broken Sky, lis AGENTS.md, docs/ODYCER_QUEST.md et BSOdycerMode.cpp. Ajoute au mode privé Odycer une aide localisée liée à la dernière réponse de /uo/quest. Réutilise RequestQuest et sa séquence. Sur out_of_range, propose de se rapprocher. Sur wrong_stage, propose de relire le journal. Sur stale, masque les informations périmées. Sur not_installed, masque l’objectif. Efface le conseil après succès. Aucun renvoi automatique ni récompense locale. Préserve le solo et les gardes de développement. Mets à jour toutes les langues et teste chaque résultat, dont une réponse tardive après reconnexion. Vérifie avec deux comptes jetables que seul le joueur concerné voit le conseil. Livre les tests, les captures avant/après et les limites sans publier.
```

## 2 · Radar de proximité

```text
Dans Broken Sky, lis AGENTS.md, docs/ODYCER_CLIENT.md et BSOdycerMode.cpp. Ajoute un radar facultatif au mode privé Entry à partir de Peers et Confirmed. Réutilise les positions Unreal converties, en centimètres. Affiche le nord fixe, une échelle en mètres et les joueurs présents dans le dernier instantané. N’utilise ni position prédite ni identifiants visibles. Retire les absents, masque les points au-delà de deux secondes sans instantané et vide le radar à la déconnexion. Garde le solo intact. Teste les quatre directions, la perte de données et le retour. Avec deux clients privés, contrôle les déplacements opposés. Documente la commande et fournis les vues avant/après des deux clients. Ne publie rien.
```

## 3 · Reçu personnel de fin de quête

```text
Dans Broken Sky, suis AGENTS.md et docs/ODYCER_QUEST.md. Dans le client Odycer privé, présente un reçu localisé une seule fois lors du passage confirmé de active à completed pour The Reeve’s Welcome. Réutilise les réponses de /uo/quest, conserve la précision des chaînes décimales xp et silver et compare badges et loaves du sac. Affiche les variations observées sans les attribuer toutes à la quête. Si la base manque, affiche seulement les totaux. Ne modifie jamais le solde. Teste les grandes valeurs, un doublon, une reconnexion déjà completed et deux joueurs indépendants. Préserve le solo, livre les tests et la comparaison visuelle sans publier.
```

## 4 · Partage de quête à concevoir côté serveur

```text
Dans Broken Sky, examine AGENTS.md, docs/ODYCER_QUEST.md, server/odycer/quest.py et les modèles JSON Ultimate Odycer. Vérifie si le serveur prend en charge une invitation de quête avec consentement. Si le contrat manque, rédige une proposition versionnée et des tests de contrat sur doublures isolées pour invitation, refus, expiration, déconnexion et acceptation simultanée. Conserve une progression individuelle et une attribution unique par joueur contrôlée par le serveur. N’envoie aucune action inconnue à /uo/quest. Garde l’interface désactivée sans capacité annoncée. Si une capacité compatible existe, réutilise le chargeur et le protocole documentés, connecte uniquement le client privé et vérifie avec deux comptes jetables. Documente précisément ce qui fonctionne et ce qui reste simulé. Ne publie rien.
```
