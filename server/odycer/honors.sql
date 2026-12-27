-- Apply to the isolated game DB after titles.sql. No client-facing grant route.
BEGIN;
CREATE TABLE IF NOT EXISTS broken_sky_clears (
    character_id bigint REFERENCES characters(id) ON DELETE CASCADE,
    dungeon text NOT NULL CHECK (length(dungeon)>0),
    PRIMARY KEY (character_id,dungeon)
);
CREATE TABLE IF NOT EXISTS broken_sky_honors (
    kind text PRIMARY KEY CHECK (kind IN ('quest','achievement','reputation','dungeon','feat')),
    title_id integer UNIQUE NOT NULL CHECK (title_id>0),
    label text NOT NULL CHECK (octet_length(label) BETWEEN 1 AND 96 AND btrim(label)<>'' AND label !~ '[[:cntrl:]]'),
    threshold integer NOT NULL CHECK (threshold>0)
);
INSERT INTO broken_sky_honors VALUES
 ('quest',710001,'Messager de l’aube',1),
 ('achievement',710002,'Étoile montante',2),
 ('reputation',710003,'Ami des peuples',300),
 ('dungeon',710004,'Briseur de sceaux',1),
 ('feat',710005,'Négociateur',1)
ON CONFLICT (kind) DO NOTHING;

CREATE OR REPLACE FUNCTION bs_honor(who bigint, kind_name text, score bigint)
RETURNS void LANGUAGE sql AS $$
    INSERT INTO broken_sky_titles(character_id,title_id,label)
    SELECT who,title_id,label FROM broken_sky_honors
    WHERE kind=kind_name AND threshold<=score
    ON CONFLICT (character_id,title_id) DO NOTHING
$$;
CREATE OR REPLACE FUNCTION bs_progress_honor() RETURNS trigger LANGUAGE plpgsql AS $$
BEGIN
    CASE TG_TABLE_NAME
    WHEN 'character_quests' THEN
        IF NEW.status='completed' AND NEW.quest_id='bs_q_the_reeves_welcome' THEN
            PERFORM bs_honor(NEW.character_id,'quest',1);
        END IF;
    WHEN 'characters' THEN
        IF NEW.level>=2 THEN PERFORM bs_honor(NEW.id,'achievement',NEW.level); END IF;
    WHEN 'character_faction_reputation' THEN
        PERFORM bs_honor(NEW.character_id,'reputation',NEW.reputation);
    WHEN 'broken_sky_clears' THEN
        PERFORM bs_honor(NEW.character_id,'dungeon',1);
    WHEN 'character_trade_receipts' THEN
        PERFORM bs_honor(least(NEW.character_a,NEW.character_b),'feat',1);
        PERFORM bs_honor(greatest(NEW.character_a,NEW.character_b),'feat',1);
    END CASE;
    RETURN NEW;
END $$;
DROP TRIGGER IF EXISTS bs_honor_grant ON character_quests;
CREATE TRIGGER bs_honor_grant AFTER INSERT OR UPDATE OF status ON character_quests
    FOR EACH ROW EXECUTE FUNCTION bs_progress_honor();
DROP TRIGGER IF EXISTS bs_honor_grant ON characters;
CREATE TRIGGER bs_honor_grant AFTER INSERT OR UPDATE OF level ON characters
    FOR EACH ROW EXECUTE FUNCTION bs_progress_honor();
DROP TRIGGER IF EXISTS bs_honor_grant ON character_faction_reputation;
CREATE TRIGGER bs_honor_grant AFTER INSERT OR UPDATE OF reputation ON character_faction_reputation
    FOR EACH ROW EXECUTE FUNCTION bs_progress_honor();
DROP TRIGGER IF EXISTS bs_honor_grant ON broken_sky_clears;
CREATE TRIGGER bs_honor_grant AFTER INSERT ON broken_sky_clears
    FOR EACH ROW EXECUTE FUNCTION bs_progress_honor();
DROP TRIGGER IF EXISTS bs_honor_grant ON character_trade_receipts;
CREATE TRIGGER bs_honor_grant AFTER INSERT ON character_trade_receipts
    FOR EACH ROW EXECUTE FUNCTION bs_progress_honor();

-- Reconcile existing evidence without changing the selected title.
SELECT bs_honor(id,'achievement',level) FROM characters WHERE level>=2 AND NOT is_deleted;
SELECT bs_honor(character_id,'quest',1) FROM character_quests
    WHERE status='completed' AND quest_id='bs_q_the_reeves_welcome';
SELECT bs_honor(character_id,'reputation',max(reputation)) FROM character_faction_reputation GROUP BY character_id;
SELECT bs_honor(character_id,'dungeon',1) FROM broken_sky_clears;
SELECT bs_honor(id,'feat',1) FROM (SELECT character_a id FROM character_trade_receipts UNION SELECT character_b FROM character_trade_receipts) AS traded;
COMMIT;
