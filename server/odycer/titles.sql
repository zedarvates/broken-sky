-- Apply once to the Broken Sky game database, before starting the game server.
BEGIN;
CREATE TABLE IF NOT EXISTS broken_sky_titles (
    character_id bigint NOT NULL REFERENCES characters(id) ON DELETE CASCADE,
    title_id integer NOT NULL CHECK (title_id > 0),
    label text NOT NULL CHECK (octet_length(label) BETWEEN 1 AND 96 AND btrim(label) <> '' AND label !~ '[[:cntrl:]]'),
    earned_at timestamptz NOT NULL DEFAULT now(),
    equipped boolean NOT NULL DEFAULT false,
    PRIMARY KEY (character_id, title_id)
);
CREATE UNIQUE INDEX IF NOT EXISTS broken_sky_one_title ON broken_sky_titles(character_id) WHERE equipped;
COMMIT;
