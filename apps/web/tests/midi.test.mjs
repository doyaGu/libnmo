import assert from 'node:assert/strict';
import test from 'node:test';
import { MidiInputs } from '../midi.mjs';

function input(id) {
    return { id, name: 'MIDI Controller', state: 'connected', onmidimessage: null };
}

function send(port) {
    port.onmidimessage?.({ data: [0x92, 60, 100], timeStamp: 10.5 });
}

test('port slots survive reordered enumeration, disconnect, and reconnect', () => {
    const a = input('A');
    const b = input('B');
    const access = { inputs: new Map([['A', a], ['B', b]]) };
    let connected;
    const accepted = [];
    const midi = new MidiInputs(
        (ports) => { connected = [...ports]; },
        (slot, message, time) => { if (connected[slot] && slot === 0) accepted.push([message, time]); }
    );
    midi.setAccess(access);
    const staleMessage = a.onmidimessage;
    send(a);
    assert.deepEqual(accepted, [[0x00643c92, 10]]);

    access.inputs = new Map([['B', b], ['A', a]]);
    access.onstatechange({ port: b });
    assert.equal(a.onmidimessage, staleMessage);
    send(b);
    assert.equal(accepted.length, 1);

    access.inputs.delete('A');
    a.state = 'disconnected';
    access.onstatechange({ port: a });
    assert.deepEqual(connected, [0, 1]);
    assert.equal(a.onmidimessage, null);
    send(b);
    assert.equal(accepted.length, 1);

    const c = input('C');
    access.inputs.set('C', c);
    a.state = 'connected';
    access.inputs.set('A', a);
    access.onstatechange({ port: a });
    assert.deepEqual(connected, [1, 1, 1]);
    staleMessage({ data: [0x92, 60, 100], timeStamp: 11 });
    send(c);
    assert.equal(accepted.length, 1);
    send(a);
    assert.equal(accepted.length, 2);
});

test('replacing a port object clears the slot before wiring the new object', () => {
    const a = input('A');
    const access = { inputs: new Map([['A', a]]) };
    const topologies = [];
    const midi = new MidiInputs((ports) => topologies.push([...ports]), () => {});
    midi.setAccess(access);
    const a2 = input('A');
    access.inputs.set('A', a2);
    access.onstatechange({ port: a2 });
    assert.deepEqual(topologies, [[1], [0], [1]]);
    assert.equal(a.onmidimessage, null);
    assert.equal(typeof a2.onmidimessage, 'function');

    const staleChange = access.onstatechange;
    midi.setAccess(null);
    staleChange();
    assert.deepEqual(topologies, [[1], [0], [1], [0]]);
    assert.equal(access.onstatechange, null);
    assert.equal(a2.onmidimessage, null);
});
