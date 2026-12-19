-- The training roster: pool-account characters made or logged in by `.bot make` (the dungeon training driver's).
--
-- A roster member stays a pool candidate for the account bookkeeping, but the pool never logs it in, counts it
-- toward Min/MaxRandomBots or logs it out on a timer: only `.bot make login` brings it online. `.bot roster
-- add|remove|list` edits it by hand. The row is removed with the character (CharacterCleanup). Loaded at pool load.
-- Never edit this file once applied.

CREATE TABLE IF NOT EXISTS `tortoise_bots_roster` (
  `character_guid` INT(10) UNSIGNED NOT NULL,
  `added_at` TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
  PRIMARY KEY (`character_guid`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8;
