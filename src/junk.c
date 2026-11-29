// SPDX-License-Identifier: GPL-2.0
#include "junk.h"
#include "messages.h"
#include "peer.h"

#include <linux/list.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/random.h>
#include <linux/ktime.h>
#include <linux/ip.h>
#include <linux/udp.h>

#define JP_MAX_PACKET_SIZE (U16_MAX - sizeof(struct iphdr) - sizeof(struct udphdr))

static int parse_b_tag(char *val, struct list_head *head)
{
	int err;
	int i;
	int len;
	u8 *pkt;
	struct jp_tag *tag;

	if (!val || strncmp(val, "0x", 2))
		return -EINVAL;
	val += 2;

	len = strlen(val);
	if (len == 0 || len % 2 != 0)
		return -EINVAL;
	len /= 2;

	pkt = kmalloc(len, GFP_KERNEL);
	if (!pkt)
		return -ENOMEM;

	for (i = len - 1; i >= 0; --i) {
		err = kstrtou8(val + i * 2, 16, pkt + i);
		if (err) {
			err = -EINVAL;
			goto error;
		}

		val[i * 2] = '\0';
	}

	tag = kzalloc(sizeof(*tag), GFP_KERNEL);
	if (!tag) {
		err = -ENOMEM;
		goto error;
	}

	tag->pkt = pkt;
	tag->pkt_size = len;

	list_add(&tag->head, head);
	return 0;

error:
	kfree(pkt);
	return err;
}

static void pkt_counter_modifier(char *buf, int len, struct wg_peer *peer)
{
	int val = atomic_read(&peer->jp_packet_counter);

	val = htonl(val);
	memcpy(buf, &val, sizeof(val));
}

static int parse_c_tag(char *val, struct list_head *head)
{
	struct jp_tag *tag;

	if (val)
		return -EINVAL;

	tag = kzalloc(sizeof(*tag), GFP_KERNEL);
	if (!tag)
		return -ENOMEM;

	tag->pkt_size = sizeof(u32);
	tag->func = pkt_counter_modifier;

	list_add(&tag->head, head);
	return 0;
}

static void unix_time_modifier(char *buf, int len, struct wg_peer *peer)
{
	u32 time = (u32)ktime_get_real_seconds();

	time = htonl(time);
	memcpy(buf, &time, sizeof(time));
}

static int parse_t_tag(char *val, struct list_head *head)
{
	struct jp_tag *tag;

	if (val)
		return -EINVAL;

	tag = kzalloc(sizeof(*tag), GFP_KERNEL);
	if (!tag)
		return -ENOMEM;

	tag->pkt_size = sizeof(u32);
	tag->func = unix_time_modifier;

	list_add(&tag->head, head);
	return 0;
}

/* Shared by <r>, <rc> and <rd>: a bounded, non-negative length. */
static int parse_random_tag(char *val, struct list_head *head, jp_modifier_func func)
{
	struct jp_tag *tag;
	int len;

	if (!val || kstrtoint(val, 10, &len) || len < 0 || len > JP_MAX_PACKET_SIZE)
		return -EINVAL;

	tag = kzalloc(sizeof(*tag), GFP_KERNEL);
	if (!tag)
		return -ENOMEM;

	tag->pkt_size = len;
	tag->func = func;

	list_add(&tag->head, head);
	return 0;
}

static void random_byte_modifier(char *buf, int len, struct wg_peer *peer)
{
	get_random_bytes(buf, len);
}

#define ALPHABET_LEN 26
#define LETTER_LEN (ALPHABET_LEN * 2)

static void random_char_modifier(char *buf, int len, struct wg_peer *peer)
{
	int i;
	u32 byte;

	for (i = 0; i < len; ++i) {
		byte = get_random_u32() % LETTER_LEN;
		buf[i] = (byte < ALPHABET_LEN) ? 'a' + byte : 'A' + byte - ALPHABET_LEN;
	}
}

#define DIGIT_LEN 10

static void random_digit_modifier(char *buf, int len, struct wg_peer *peer)
{
	int i;

	for (i = 0; i < len; ++i)
		buf[i] = '0' + get_random_u32() % DIGIT_LEN;
}

int jp_parse_tags(char *str, struct list_head *head)
{
	char *key;
	char *val;
	int err;

	while (true) {
		strsep(&str, "<");
		val = strsep(&str, ">");
		if (!val)
			break;

		key = strsep(&val, " ");

		if (!strcmp(key, "b"))
			err = parse_b_tag(val, head);
		else if (!strcmp(key, "c"))
			err = parse_c_tag(val, head);
		else if (!strcmp(key, "t"))
			err = parse_t_tag(val, head);
		else if (!strcmp(key, "r"))
			err = parse_random_tag(val, head, random_byte_modifier);
		else if (!strcmp(key, "rc"))
			err = parse_random_tag(val, head, random_char_modifier);
		else if (!strcmp(key, "rd"))
			err = parse_random_tag(val, head, random_digit_modifier);
		else
			err = -EINVAL;

		if (err)
			return err;
	}

	return 0;
}

void jp_tag_free(struct jp_tag *tag)
{
	kfree(tag->pkt);
}

void jp_spec_free(struct jp_spec *spec)
{
	kfree(spec->desc);
	spec->desc = NULL;
	kfree(spec->pkt);
	spec->pkt = NULL;
	kfree(spec->mods);
	spec->mods = NULL;
	spec->pkt_size = 0;
	spec->mods_size = 0;
}

/*
 * Parses @str into @next without touching any live spec. @next must be
 * zero-initialised; on failure it is left empty, on success it owns the
 * buffers until handed to jp_spec_install() or jp_spec_free().
 */
int jp_spec_prepare(struct jp_spec *next, const char *str)
{
	int err = 0;
	int pkt_size, mods_size;
	struct jp_tag *tag, *tmp;
	struct jp_modifier *mod;
	char *buf = NULL;
	LIST_HEAD(head);

	next->desc = kstrdup(str, GFP_KERNEL);
	if (!next->desc) {
		err = -ENOMEM;
		goto error;
	}

	buf = kstrdup(next->desc, GFP_KERNEL);
	if (!buf) {
		err = -ENOMEM;
		goto error;
	}

	err = jp_parse_tags(buf, &head);
	if (err)
		goto error;

	pkt_size = 0;
	mods_size = 0;

	list_for_each_entry(tag, &head, head) {
		if (tag->pkt_size < 0 || tag->pkt_size > JP_MAX_PACKET_SIZE - pkt_size) {
			err = -EMSGSIZE;
			goto error;
		}
		pkt_size += tag->pkt_size;

		if (tag->func)
			++mods_size;
	}

	next->pkt = kzalloc(pkt_size, GFP_KERNEL);
	next->mods = kcalloc(mods_size, sizeof(*next->mods), GFP_KERNEL);
	if (!next->pkt || !next->mods) {
		err = -ENOMEM;
		goto error;
	}

	list_for_each_entry_reverse(tag, &head, head) {
		if (tag->pkt)
			memcpy(next->pkt + next->pkt_size, tag->pkt, tag->pkt_size);

		if (tag->func) {
			mod = next->mods + next->mods_size;
			mod->func = tag->func;
			mod->buf = (char *)next->pkt + next->pkt_size;
			mod->buf_len = tag->pkt_size;

			next->mods_size++;
		}

		next->pkt_size += tag->pkt_size;
	}

error:
	list_for_each_entry_safe(tag, tmp, &head, head) {
		jp_tag_free(tag);
		list_del(&tag->head);
		kfree(tag);
	}

	kfree(buf);
	if (err)
		jp_spec_free(next);
	return err;
}

/*
 * Publishes a spec built by jp_spec_prepare(). Cannot fail; the previous
 * buffers are released outside the lock and @next is left empty.
 */
void jp_spec_install(struct jp_spec *spec, struct jp_spec *next)
{
	struct jp_spec old;

	mutex_lock(&spec->lock);
	old.desc = spec->desc;
	old.pkt = spec->pkt;
	old.mods = spec->mods;
	spec->desc = next->desc;
	spec->pkt = next->pkt;
	spec->mods = next->mods;
	spec->pkt_size = next->pkt_size;
	spec->mods_size = next->mods_size;
	mutex_unlock(&spec->lock);

	kfree(old.desc);
	kfree(old.pkt);
	kfree(old.mods);

	next->desc = NULL;
	next->pkt = NULL;
	next->mods = NULL;
	next->pkt_size = 0;
	next->mods_size = 0;
}

int jp_spec_setup(struct jp_spec *spec, const char *str)
{
	struct jp_spec next = {0};
	int err;

	if (str == NULL)
		return 0;

	err = jp_spec_prepare(&next, str);
	if (err)
		return err;

	jp_spec_install(spec, &next);
	return 0;
}

void jp_spec_applymods(struct jp_spec *spec, struct wg_peer *peer)
{
	int i;
	struct jp_modifier *mod;

	for (i = 0; i < spec->mods_size; i++) {
		mod = &spec->mods[i];
		if (mod->func)
			mod->func(mod->buf, mod->buf_len, peer);
	}
}
