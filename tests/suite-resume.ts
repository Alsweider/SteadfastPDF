// Resume only serial suite tests. The parallel batch still runs in full.
export function parseResumeFrom(argv: readonly string[]): string | undefined {
  const pos = argv.indexOf("-from");
  if (pos < 0) return undefined;
  const name = argv[pos + 1];
  if (!name || name.startsWith("-") || argv.lastIndexOf("-from") !== pos) {
    throw new Error("-from requires exactly one serial test name");
  }
  return name;
}

export function selectSerialTests<T extends readonly [string, unknown]>(
  tests: readonly T[], from?: string,
): T[] {
  if (from === undefined) return [...tests];
  const index = tests.findIndex(([name]) => name === from);
  if (index < 0) {
    throw new Error(`Unknown serial test '${from}' for -from (parallel tests cannot be resume points)`);
  }
  return tests.slice(index);
}
