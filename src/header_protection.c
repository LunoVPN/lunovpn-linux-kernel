// SPDX-License-Identifier: GPL-2.0
#include "header_protection.h"
#include "device.h"

#include <crypto/chacha.h>
#include <linux/string.h>

bool awg_header_protection_init(struct chacha_state *state, struct wg_device *wg, u8 *nonce)
{
	struct header_protection *p = &wg->header_protection;
	bool res = false;
	u8 iv[16];

	read_lock_bh(&p->lock);
	if (!p->has_protection)
		goto out;

	memset(iv, 0, 4);
	memcpy(iv + 4, nonce, 12);

	chacha_init(state, p->key, iv);
	res = true;
out:
	read_unlock_bh(&p->lock);
	return res;
}

void awg_header_protection_set_key(struct header_protection *p,
				   const u8 key[HEADER_PROTECTION_KEY_SIZE])
{
	int i;

	write_lock_bh(&p->lock);
	for (i = 0; i < CHACHA_KEY_WORDS; ++i)
		p->key[i] = get_unaligned_le32(key + i * sizeof(u32));
	WRITE_ONCE(p->has_protection, true);
	write_unlock_bh(&p->lock);
}

/* Disables header protection and wipes the key material. */
void awg_header_protection_clear(struct header_protection *p)
{
	write_lock_bh(&p->lock);
	WRITE_ONCE(p->has_protection, false);
	memzero_explicit(p->key, sizeof(p->key));
	write_unlock_bh(&p->lock);
}

bool awg_header_protection_get_key(struct header_protection *p, u8 key[HEADER_PROTECTION_KEY_SIZE])
{
	bool available;
	int i;

	read_lock_bh(&p->lock);
	available = p->has_protection;
	for (i = 0; i < CHACHA_KEY_WORDS; ++i)
		put_unaligned_le32(p->key[i], key + i * sizeof(u32));
	read_unlock_bh(&p->lock);
	return available;
}

/* An all-zero key is the "remove" value, mirroring WGDEVICE_A_PRIVATE_KEY. */
bool awg_header_protection_key_is_zero(const u8 key[HEADER_PROTECTION_KEY_SIZE])
{
	return !memchr_inv(key, 0, HEADER_PROTECTION_KEY_SIZE);
}
