// Keep logical port numbers stable for the lifetime of the page. A gap
// remains reserved for the disconnected Web MIDI port's id.
export class MidiInputs {
    constructor(publish, receive) {
        this.publish = publish;
        this.receive = receive;
        this.access = null;
        this.slots = new Map();
    }

    setAccess(access) {
        if (this.access) this.access.onstatechange = null;
        this.access = access;
        if (access) {
            access.onstatechange = () => {
                if (this.access === access) this.refresh();
            };
        }
        this.refresh();
    }

    connections() {
        const connected = new Uint8Array(this.slots.size);
        for (const slot of this.slots.values()) connected[slot.index] = slot.input ? 1 : 0;
        return connected;
    }

    refresh() {
        const inputs = this.access?.inputs;
        let replaced = false;
        for (const [id, slot] of this.slots) {
            const next = inputs?.get(id);
            if (!slot.input || (slot.input === next && next.state === 'connected')) continue;
            slot.input.onmidimessage = null;
            slot.input = null;
            replaced ||= next?.state === 'connected';
        }
        // A new input object for the same id also starts with clean note state.
        if (replaced) this.publish(this.connections());

        for (const input of inputs?.values() ?? []) {
            if (input.state !== 'connected') continue;
            let slot = this.slots.get(input.id);
            if (!slot) {
                slot = { index: this.slots.size, input: null };
                this.slots.set(input.id, slot);
            }
            if (slot.input === input) continue;
            slot.input = input;
            const handleMessage = ({ data, timeStamp }) => {
                if (input.onmidimessage !== handleMessage || input.state !== 'connected') return;
                const status = data[0];
                if (status >= 0x80 && status < 0xf0) {
                    this.receive(slot.index, status | (data[1] << 8) | (data[2] << 16), timeStamp >>> 0);
                }
            };
            input.onmidimessage = handleMessage;
        }
        this.publish(this.connections());
    }
}
