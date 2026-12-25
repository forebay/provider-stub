#ifndef CONNECTOR_STUB_CLOCK_H
#define CONNECTOR_STUB_CLOCK_H

/** Milliseconds since the Unix epoch, the time every accounts call and reset is given in. */
double stub_clock_now(void);

/**
 * Milliseconds since a moment of the system's own choosing, which only ever go forward and which setting the system's
 * time does not move: what a wait counts in.
 */
double stub_clock_steady(void);

/** Blocks the calling thread for `milliseconds`. */
void stub_clock_pause(unsigned milliseconds);

/** A fraction in [0, 1), from a generator seeded once from the clock and shared under a lock by every thread. */
double stub_random_fraction(void);

#endif
