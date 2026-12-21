#ifndef PROVIDER_STUB_CLOCK_H
#define PROVIDER_STUB_CLOCK_H

/** Milliseconds since the Unix epoch, the time every accounts call and reset is given in. */
double stub_clock_now(void);

/** Blocks the calling thread for `milliseconds`. */
void stub_clock_pause(unsigned milliseconds);

/** A fraction in [0, 1), from a generator seeded once from the clock and shared under a lock by every thread. */
double stub_random_fraction(void);

#endif
