import { describe, expect, test } from "bun:test";
import { parseResumeFrom, selectSerialTests } from "./suite-resume";

const serial = [["first", 1], ["fast", 2], ["slow", 3], ["last", 4]] as const;
describe("serial test suite resumption", () => {
  test("without -from, every serial test runs", () => {
    expect(parseResumeFrom(["--no-build"])).toBeUndefined();
    expect(selectSerialTests(serial)).toEqual(serial);
  });
  test("starting at the first test keeps every test", () => {
    expect(selectSerialTests(serial, "first")).toEqual(serial);
  });
  test("resume at a fast test", () => {
    expect(selectSerialTests(serial, parseResumeFrom(["-ng", "-from", "fast"]))).toEqual(serial.slice(1));
  });
  test("resume through the slow group", () => {
    expect(selectSerialTests(serial, "slow")).toEqual(serial.slice(2));
  });
  test("resume at the last test", () => {
    expect(selectSerialTests(serial, "last")).toEqual(serial.slice(3));
  });
  test("unknown or parallel-only names must fail", () => {
    expect(() => selectSerialTests(serial, "unknown")).toThrow("Unknown serial test");
    expect(() => selectSerialTests(serial, "parallel")).toThrow("Unknown serial test");
  });
  test("missing, option-like and repeated values must fail", () => {
    expect(() => parseResumeFrom(["-from"])).toThrow();
    expect(() => parseResumeFrom(["-from", "--no-build"])).toThrow();
    expect(() => parseResumeFrom(["-from", "fast", "-from", "slow"])).toThrow();
  });
});
