// Directional focus and controller input for the Home page, kept free of the
// DOM so it can be tested.

export type Direction = 'up' | 'down' | 'left' | 'right';

export interface Box {
  left: number;
  top: number;
  right: number;
  bottom: number;
}

const middle = (from: number, to: number): number => (from + to) / 2;

/** Index of the closest box in a direction, or -1 at the edge. */
export function nextInDirection(boxes: Box[], current: number, direction: Direction): number {
  const from = boxes[current];
  if (!from) return boxes.length ? 0 : -1;
  const horizontal = direction === 'left' || direction === 'right';
  const forward = direction === 'right' || direction === 'down';
  let best = -1;
  let bestScore = Infinity;
  boxes.forEach((box, index) => {
    if (index === current) return;
    // Half a pixel of tolerance absorbs fractional layout positions.
    const gap = horizontal
      ? forward
        ? box.left - from.right
        : from.left - box.right
      : forward
        ? box.top - from.bottom
        : from.top - box.bottom;
    if (gap < -0.5) return;
    const overlap = horizontal
      ? Math.min(box.bottom, from.bottom) - Math.max(box.top, from.top)
      : Math.min(box.right, from.right) - Math.max(box.left, from.left);
    // Left and right stay in the row; up and down may land on a shorter row.
    if (horizontal && overlap <= 0) return;
    const sideways = horizontal
      ? Math.abs(middle(box.top, box.bottom) - middle(from.top, from.bottom))
      : Math.abs(middle(box.left, box.right) - middle(from.left, from.right));
    const score = Math.max(0, gap) * 4 + (overlap > 0 ? 0 : 1000) + sideways;
    if (score < bestScore) {
      best = index;
      bestScore = score;
    }
  });
  return best;
}

export type PadCommand = Direction | 'select' | 'back' | 'search' | 'tab' | 'previous' | 'next';

// Standard mapping: https://w3c.github.io/gamepad/#remapping
const padButtons: Record<number, PadCommand> = {
  0: 'select',
  1: 'back',
  2: 'search',
  3: 'tab',
  4: 'previous',
  5: 'next',
  12: 'up',
  13: 'down',
  14: 'left',
  15: 'right',
};

const STICK_THRESHOLD = 0.6;
const REPEAT_DELAY_MS = 400;
const REPEAT_INTERVAL_MS = 110;
const repeating = new Set<PadCommand>(['up', 'down', 'left', 'right']);

export interface PadState {
  buttons: readonly { pressed: boolean }[];
  axes: readonly number[];
}

export function heldCommands(pads: readonly (PadState | null)[]): Set<PadCommand> {
  const held = new Set<PadCommand>();
  for (const pad of pads) {
    if (!pad) continue;
    pad.buttons.forEach((button, index) => {
      if (button.pressed && padButtons[index]) held.add(padButtons[index]);
    });
    const [x = 0, y = 0] = pad.axes;
    if (Math.abs(x) >= STICK_THRESHOLD && Math.abs(x) >= Math.abs(y))
      held.add(x < 0 ? 'left' : 'right');
    else if (Math.abs(y) >= STICK_THRESHOLD) held.add(y < 0 ? 'up' : 'down');
  }
  return held;
}

/** Turns held buttons into single presses, repeating only directions. */
export class PadRepeater {
  // null means held since before Home had focus: ignored until released.
  private readonly due = new Map<PadCommand, number | null>();

  update(held: Set<PadCommand>, now: number): PadCommand[] {
    const fired: PadCommand[] = [];
    for (const command of [...this.due.keys()]) if (!held.has(command)) this.due.delete(command);
    for (const command of held) {
      if (!this.due.has(command)) {
        fired.push(command);
        this.due.set(command, repeating.has(command) ? now + REPEAT_DELAY_MS : null);
        continue;
      }
      const due = this.due.get(command) ?? null;
      if (due !== null && now >= due) {
        fired.push(command);
        this.due.set(command, now + REPEAT_INTERVAL_MS);
      }
    }
    return fired;
  }

  /** Call while the page is not focused, so a game's buttons never act here. */
  suspend(held: Set<PadCommand>): void {
    this.due.clear();
    for (const command of held) this.due.set(command, null);
  }
}
