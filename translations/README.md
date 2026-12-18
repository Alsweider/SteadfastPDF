# SteadfastPDF offline translations

`upstream.txt` is the unchanged [SumatraPDF translation snapshot](https://github.com/sumatrapdfreader/sumatrapdf/blob/d92ff103e9364083dabedef924b612d6a1652fd6/translations/translations.txt), Git blob `efd27f8fe8dbd12d8b77b9dea56addfd68fdf2ff`, from the last tree before the tracked catalog was removed. Credits go to the SumatraPDF translation contributors. See the upstream project's [license notices](https://github.com/sumatrapdfreader/sumatrapdf/blob/d92ff103e9364083dabedef924b612d6a1652fd6/readme.md) and COPYING in this repository.

`overrides.txt` is maintained by SteadfastPDF. Overrides apply per exact English key and language, without removing existing translations for other languages. Incompatible historical printf placeholders or URL targets are omitted rather than reused. The runtime looks up exact source strings and falls back to English for missing entries. Already translated but unused historical strings are inert.

After editing overrides, run `bun cmd/steadfast-translations.ts --write`. Run `bun cmd/steadfast-translations.ts --audit` for current German source coverage and remaining keys. Both Classic and NG package the checked-in `catalog.txt`; builds do not call translators, require an API key, or perform a translation download. The existing upstream maintenance tool is not used by this pipeline.

Thanks to [@ufobugs](https://github.com/ufobugs) for the catalog-reuse idea in [SumatraPDF PR #6515](https://github.com/sumatrapdfreader/sumatrapdf/pull/6515).
