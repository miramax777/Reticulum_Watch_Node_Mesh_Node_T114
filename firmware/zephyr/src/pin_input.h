#ifndef T114_PIN_INPUT_H
#define T114_PIN_INPUT_H

#include <stdbool.h>
#include <stdint.h>

enum pin_result { PIN_MORE, PIN_READY, PIN_INVALID, PIN_CANCEL };

struct pin_input {
	uint32_t value;
	unsigned int digits;
	bool invalid;
};

static inline void pin_reset(struct pin_input *input)
{
	*input = (struct pin_input){0};
}

/* No echo and no implicit submission: exactly six digits followed by CR/LF. */
static inline enum pin_result pin_feed(struct pin_input *input, unsigned char ch)
{
	if (ch == 'n' || ch == 'N' || ch == 0x1b) {
		pin_reset(input);
		return PIN_CANCEL;
	}
	if (ch == '\r' || ch == '\n') {
		if (input->digits == 6 && !input->invalid) {
			return PIN_READY;
		}
		bool empty = input->digits == 0 && !input->invalid;
		pin_reset(input);
		return empty ? PIN_MORE : PIN_INVALID;
	}
	if (ch == '\b' || ch == 0x7f) {
		if (input->digits && !input->invalid) {
			input->value /= 10;
			input->digits--;
		}
		return PIN_MORE;
	}
	if (ch < '0' || ch > '9' || input->digits == 6) {
		/* Reject the whole line; never silently truncate a pasted PIN. */
		input->invalid = true;
	} else if (!input->invalid) {
		input->value = input->value * 10 + ch - '0';
		input->digits++;
	}
	return PIN_MORE;
}

#endif
