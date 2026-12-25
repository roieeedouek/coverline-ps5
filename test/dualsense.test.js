import test from 'node:test';
import assert from 'node:assert/strict';
import { Trigger, crc32, encodeOutput, wrapBluetooth, parseInput, parseCalibration, DEFAULT_CAL } from '../src/dualsense.js';

test('crc32 matches the standard check value', () => {
  assert.equal(crc32(new TextEncoder().encode('123456789')), 0xcbf43926);
});

test('trigger effects are 11 bytes with the documented packing', () => {
  assert.deepEqual([...Trigger.weapon(2, 5, 8)], [0x25, 0x24, 0, 7, 0, 0, 0, 0, 0, 0, 0]);
  assert.deepEqual([...Trigger.resist(0, 8)], [0x21, 0xff, 0x03, 0xff, 0xff, 0xff, 0x3f, 0, 0, 0, 0]);
  const v = Trigger.vibrate(9, 1, 12);
  assert.deepEqual([...v], [0x26, 0, 2, 0, 0, 0, 0, 0, 0, 12, 0]);
  assert.equal(Trigger.weapon(2, 5, 0)[0], 0x05);
});

test('output block puts each field where the firmware expects it', () => {
  const b = encodeOutput({ strong: 200, weak: 90, right: Trigger.weapon(2, 5, 8), light: [1, 2, 3], players: 0x15 });
  assert.equal(b.length, 47);
  assert.equal(b[0], 0x07); // rumble + right trigger only
  assert.deepEqual([b[2], b[3]], [90, 200]);
  assert.equal(b[10], 0x25);
  assert.equal(b[21], 0);
  assert.deepEqual([...b.subarray(43)], [0x15, 1, 2, 3]);
});

test('bluetooth wrapper is signed over the 0xA2 header', () => {
  const b = wrapBluetooth(encodeOutput({}), 3);
  assert.equal(b.length, 77);
  assert.equal(b[0], 0x30);
  assert.equal(new DataView(b.buffer).getUint32(73, true), crc32([0xa2, 0x31], b.subarray(0, 73)));
});

test('input report decodes buttons, triggers and motion', () => {
  const view = new DataView(new ArrayBuffer(63));
  view.setUint8(4, 255);
  view.setUint8(5, 51);
  view.setUint8(7, 0x08 | 0x80);
  view.setUint8(8, 0x20);
  view.setInt16(17, 16384, true);
  view.setInt16(23, 8192, true);
  const s = parseInput(view, 0, DEFAULT_CAL);
  assert.equal(s.l2, 1);
  assert.equal(s.r2, 0.2);
  assert.ok(s.buttons.triangle && s.buttons.options && !s.buttons.cross);
  assert.equal(s.gyro[1], 1000);
  assert.equal(s.accel[1], 1);
});

test('calibration scales are used, and garbage falls back to defaults', () => {
  const v = new DataView(new ArrayBuffer(41));
  for (const o of [7, 11, 15]) { v.setInt16(o, 8800, true); v.setInt16(o + 2, -8800, true); }
  v.setInt16(19, 540, true); v.setInt16(21, 540, true);
  for (const o of [23, 27, 31]) { v.setInt16(o, 8200, true); v.setInt16(o + 2, -8100, true); }
  const c = parseCalibration(v);
  assert.ok(Math.abs(c.gyro[0].scale - 1080 / 17600) < 1e-9);
  assert.equal(c.accel[1].bias, 50);
  assert.equal(parseCalibration(new DataView(new ArrayBuffer(41))), DEFAULT_CAL);
});
