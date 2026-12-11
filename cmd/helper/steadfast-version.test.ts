import { describe, expect, test } from "bun:test";
import { steadfastVersion } from "./steadfast-version";

describe("steadfastVersion", () => {
  test("parses an alpha release", () => {
    expect(steadfastVersion("0.1.0-alpha.3")).toEqual({
      version: "0.1.0-alpha.3",
      tag: "v0.1.0-alpha.3",
      versionKey: "0.1.0.0.3",
      resourceVersion: "0,1,0,3",
    });
  });

  test("parses a stable release after its alpha versions", () => {
    const alpha = steadfastVersion("0.1.0-alpha.3")!;
    const stable = steadfastVersion("0.1.0")!;
    expect(stable.versionKey).toBe("0.1.0.1.0");
    expect(stable.resourceVersion).toBe("0,1,0,65535");
    expect(stable.versionKey > alpha.versionKey).toBe(true);
  });

  test("rejects unsupported version formats", () => {
    expect(() => steadfastVersion("v0.1.0")).toThrow();
    expect(() => steadfastVersion("0.1")).toThrow();
    expect(() => steadfastVersion("0.1.0-beta.1")).toThrow();
    expect(() => steadfastVersion("0.1.0-alpha.0")).toThrow();
    expect(() => steadfastVersion("65536.1.0")).toThrow();
    expect(() => steadfastVersion("0.1.0-alpha.65536")).toThrow();
  });

  test("returns undefined when no release version is supplied", () => {
    expect(steadfastVersion("")).toBeUndefined();
    expect(steadfastVersion(undefined)).toBeUndefined();
  });
});
