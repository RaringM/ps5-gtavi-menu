# Contributing

Corrections, translations and new features are welcome. [Building](docs/building.md) has the tools and the commands, and
[Architecture](docs/ARCHITECTURE.md) shows how the parts fit together.

## Where things are

| You want to change | Look in |
| --- | --- |
| a row, a page or its text | `src/menu/features/`, one folder for each part of the menu; search for the English text |
| a translation | `config/menu-locale/`, one file for each language: the English text, a tab, the translation. Copy the first line from `es.tsv` and change it |
| how the menu looks | `src/menu/ui/` and `src/menu/present/` |
| how it gets into the game | `src/loader/` and `src/platform/` |
| addresses of this version of the game | `src/target/` |
| the build | `Makefile`, `make/` and `Containerfile` |

## Good to know

- After you change text or a translation, run `python3 tools/gen/gen_gtavi_menu_locale.py`. It sees a new language file
  only after `git add`.
- A row's English text is also its key in the translations, and for a feature that stays on also in
  `src/menu/core/worker_held.def`. If you rename a row, change the text in every file that has it: the first column of
  `config/menu-locale/*.tsv`, and `worker_held.def`, where nothing warns you if you forget. Then run the command above.
  The row's number and its short name in `worker_held.def`, such as `super_jump`, stay as they are.
- The other tables in `src/generated/` are made from the game's own files. Do not edit them. Tell us what is wrong, and we
  make the table again.
- Every row has a number (`.id`) that favorites and settings files keep forever. Give a new row any free number that no
  `GTAVI_ID_RANGE` covers. We may change it before it goes in.

## What we ask

- `make` builds it.
- Say what you tried on a console, and on which firmware. "Not tried" is a fine answer.
- One subject for each change, with a title that says what is different for a player or a builder.
- No game files, decrypted data or keys.
- No code without a license that fits GPL-3.0-or-later. Name the source of anything that is not yours.

Our tests need files of the game that we cannot publish, so we run them on your change ourselves.

What you contribute is under the [license of this project](LICENSE).
