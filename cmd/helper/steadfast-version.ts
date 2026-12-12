// Shared SteadfastPDF release version parsing for Classic and NG builds.
// Set STEADFASTPDF_VERSION to the version without the leading "v", e.g.
// 0.1.0-alpha.3 or 0.1.0.
export const steadfastVersionEnv = "STEADFASTPDF_VERSION";

export type SteadfastVersion = {
  version: string;
  tag: string;
  versionKey: string;
  resourceVersion: string;
  isPrerelease: boolean;
};

const versionRx = /^(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)(?:-alpha\.([1-9]\d*))?$/;

export function steadfastVersion(value = process.env[steadfastVersionEnv]): SteadfastVersion | undefined {
  if (!value) return undefined;

  const match = versionRx.exec(value);
  if (!match) {
    throw new Error(`${steadfastVersionEnv}=${value}: expected M.m.p or M.m.p-alpha.n`);
  }

  const [, majorText, minorText, patchText, alphaText] = match;
  const [major, minor, patch] = [majorText, minorText, patchText].map(Number);
  const alpha = alphaText === undefined ? undefined : Number(alphaText);
  const parts = [major, minor, patch, alpha ?? 0];

  // Windows VERSIONINFO fields are 16-bit unsigned integers.
  if (!parts.every((part) => Number.isSafeInteger(part) && part <= 65535)) {
    throw new Error(`${steadfastVersionEnv}=${value}: version components must be between 0 and 65535`);
  }

  const versionKey =
    alpha === undefined
      ? `${major}.${minor}.${patch}.1.0`
      : `${major}.${minor}.${patch}.0.${alpha}`;

  // Stable releases sort after prereleases of the same major.minor.patch.
  const resourceVersion = `${major},${minor},${patch},${alpha ?? 65535}`;

  return {
    version: value,
    tag: `v${value}`,
    versionKey,
    resourceVersion,
    isPrerelease: alpha !== undefined,
  };
}
