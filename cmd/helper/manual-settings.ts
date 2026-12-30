// Both generators use the same path convention as SettingItem::name.
// A compact tuple is edited as one value. An array describes one repeated record.
type ManualField = {
  Name: string;
  Type: { name: string };
  Default: unknown;
  NotSaved: boolean;
  OmitFromDocs: boolean;
  Secret: boolean;
  Internal: boolean;
};

export function collectManualSettings<F extends ManualField>(
  fields: F[],
  isComment: (field: F) => boolean,
  initDefault: (field: F) => string,
  describe: (field: F) => string,
) {
  const result: { key: string; setting: string; description: string; type: string }[] = [];
  function visit(list: F[], prefix: string, managed: boolean) {
    for (const f of list) {
      if (f.NotSaved || f.OmitFromDocs || f.Secret || isComment(f)) continue;
      const key = prefix + f.Name;
      const kind = f.Type.name;
      const group = ["Array", "Struct", "StructPtr"].includes(kind);
      const internal = managed || (f.Internal && !["OfflineMode", "EnableAI", "EnableOnlineTranslation"].includes(key));
      const type = group ? (kind === "Array" ? "List of records" : "Group") : kind;
      let description = describe(f)
        .replace(/\[([^\]]+)\]\(https?:\/\/[^)]+\)/g, "$1")
        .replace(/ See docs for more information\.?/g, "")
        // Keep product names such as SumatraPDF Web and the File Picker command intact.
        .replace(/\bSumatraPDF\b(?! Web| File Picker|-settings)/g, "SteadfastPDF");
      if (key === "DisableCrashReports")
        description =
          "Inherited upload preference. SteadfastPDF does not upload crash reports automatically, even when this option is false.";
      if (key === "SaveSessionInterval")
        description += ". Range: 0 to 1440 minutes. This does not save edits to the PDF.";
      if (key === "CheckForUpdates") description += ". Checks are suspended in offline mode.";

      result.push({
        key,
        setting: group ? key + " [ ... ]" : prefix + initDefault(f).trim(),
        type: type + (internal ? " (managed)" : ""),
        description,
      });
      if (group) visit(f.Default as F[], key + ".", internal);
    }
  }
  visit(fields, "", false);
  return result;
}
