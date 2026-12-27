-- Read-only projection. Earned titles survive a loss of standing.
CREATE OR REPLACE VIEW broken_sky_progress AS
SELECT c.id AS character_id, h.title_id::bigint AS title_id, h.label,
       CASE h.kind WHEN 'quest' THEN 1 WHEN 'achievement' THEN 2
         WHEN 'reputation' THEN 3 WHEN 'dungeon' THEN 4 WHEN 'feat' THEN 5 END::bigint AS category,
       h.threshold::bigint AS goal,
       CASE WHEN t.title_id IS NOT NULL THEN h.threshold
            WHEN h.kind='achievement' THEN least(c.level,h.threshold)
            WHEN h.kind='reputation' THEN least(h.threshold,greatest(0,
              (SELECT max(f.reputation) FROM character_faction_reputation f WHERE f.character_id=c.id)))
            ELSE 0 END::bigint AS progress,
       (t.title_id IS NOT NULL)::int::bigint AS earned
FROM characters c CROSS JOIN broken_sky_honors h
LEFT JOIN broken_sky_titles t ON t.character_id=c.id AND t.title_id=h.title_id
WHERE NOT c.is_deleted;
