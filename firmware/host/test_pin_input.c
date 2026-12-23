#include <assert.h>
#include <string.h>
#include "../zephyr/src/pin_input.h"

static enum pin_result feed(struct pin_input *input, const char *text)
{
	enum pin_result result = PIN_MORE;
	for (size_t i = 0; i < strlen(text); i++) {
		result = pin_feed(input, text[i]);
	}
	return result;
}

int main(void)
{
	struct pin_input input = {0};
	assert(feed(&input, "041057") == PIN_MORE);
	assert(pin_feed(&input, '\r') == PIN_READY && input.value == 41057);
	pin_reset(&input);
	assert(feed(&input, "000000\n") == PIN_READY && input.value == 0);
	pin_reset(&input);
	assert(feed(&input, "12345\r\n") == PIN_MORE); /* invalid line reset, then empty LF */
	assert(feed(&input, "1234567\b\n") == PIN_INVALID); /* no truncation */
	assert(feed(&input, "12x456\n") == PIN_INVALID);
	assert(feed(&input, "12 456\n") == PIN_INVALID);
	assert(feed(&input, "1234\b567\n") == PIN_READY && input.value == 123567);
	pin_reset(&input);
	assert(feed(&input, "123N") == PIN_CANCEL && input.digits == 0);
	assert(feed(&input, "999999\r") == PIN_READY && input.value == 999999);
	pin_reset(&input); /* disconnect/new prompt cannot inherit partial digits */
	assert(feed(&input, "123") == PIN_MORE);
	pin_reset(&input);
	assert(feed(&input, "456\n") == PIN_INVALID);
	return 0;
}
