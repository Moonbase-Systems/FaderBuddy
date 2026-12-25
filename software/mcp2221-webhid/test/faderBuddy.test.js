/*
 * Copyright 2026 Scott Bezek
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

// node --test (no dependencies). The replies are the ones that the firmware test
// checks, see firmware/test/i2c_frame/vectors.txt.

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { test } from 'node:test';

import { crc16, FaderBuddy } from '../src/faderBuddy.js';

const vectors = new Map(
    readFileSync(new URL('../../../firmware/test/i2c_frame/vectors.txt', import.meta.url), 'utf8')
        .split('\n')
        .filter((line) => line && !line.startsWith('#'))
        .map((line) => line.split(' '))
        .map(([name, , request, reply]) => [name, { request, reply: Buffer.from(reply, 'hex') }]));

// A fader that knows one vector
class Bus {
    constructor(version, vector) {
        this.version = version;
        this.vector = vector;
        this.writes = [];
        this.damageReads = 0;
        this.loseWrites = 0;
    }
    async readI2cBlock(address, reg, length) {
        this.writes.push(Buffer.from([reg]).toString('hex'));
        return { buffer: new Uint8Array(length).fill(reg === 0 ? this.version : 0).buffer };
    }
    async writeI2cBlock(address, command, length, data) {
        if (this.loseWrites-- > 0) throw new Error('no ACK');
        this.writes.push(Buffer.from([command, ...data.subarray(0, length)]).toString('hex'));
    }
    async i2cRead(address, length) {
        const reply = new Uint8Array(length).fill(0xFF);
        reply.set(this.vector.reply.subarray(0, length));
        if (this.damageReads-- > 0) reply[1] ^= 0x04;
        return { buffer: reply.buffer };
    }
}

function fader(name, version = 6) {
    const vector = vectors.get(name);
    const bus = new Bus(version, vector);
    const f = new FaderBuddy(bus);
    f.seq = parseInt(vector.request.slice(2, 4), 16);
    return { f, bus, vector };
}

test('CRC-16/CCITT-FALSE', () => assert.equal(crc16(Buffer.from('123456789')), 0x29B1));

const calls = {
    serial: [(f) => f.readSerial(), new Uint8Array([0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xAA])],
    active_layer_read: [(f) => f.readActiveLayer(), 0],
    active_layer_write: [(f) => f.setActiveLayer(0), undefined],
    cal_touch: [(f) => f.calibrateTouch(), undefined],
    target_write: [(f) => f.setLayerTarget(5, 0xC8), undefined],
    target_read: [(f) => f.readLayerTarget(5), 0xC8],
    haptic_write: [(f) => f.setLayerHapticConfig(2, 2, 5, 3), undefined],
    haptic_read: [(f) => f.readLayerHapticConfig(2), { mode: 2, detentCount: 5, detentStrength: 3 }],
};
for (const [name, [call, expected]] of Object.entries(calls)) {
    test(name, async () => {
        const { f, bus, vector } = fader(name);
        assert.deepEqual(await call(f), expected);
        assert.deepEqual(bus.writes, ['00', vector.request]);
    });
}

test('repeats the same bytes after a damaged reply and a lost write', async () => {
    const { f, bus, vector } = fader('target_read');
    bus.damageReads = 1;
    assert.equal(await f.readLayerTarget(5), 0xC8);
    assert.deepEqual(bus.writes, ['00', vector.request, vector.request]);

    const lost = fader('target_read');
    lost.bus.loseWrites = 2;
    assert.equal(await lost.f.readLayerTarget(5), 0xC8);
});

test('gives up after three tries', async () => {
    const { f, bus } = fader('target_read');
    bus.damageReads = 3;
    await assert.rejects(f.readLayerTarget(5), /damaged reply/);
    assert.equal(bus.writes.length, 4);
});

test('reports a refusal', async () => {
    const { f } = fader('refused_value');
    await assert.rejects(f.readLayerTarget(8), /reason 5/);
});

test('speaks to protocol v5 without frames', async () => {
    const { f, bus } = fader('target_write', 5);
    await f.setLayerTarget(5, 0xC8);
    await f.calibrateTouch();
    assert.deepEqual(bus.writes, ['00', '0e05c8', '04']);
});
