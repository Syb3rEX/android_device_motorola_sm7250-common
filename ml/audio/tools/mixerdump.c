/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * Dump all mixer controls as TSV: id, type, num, name, range or enum items
 */
#include <stdio.h>
#include <stdlib.h>
#include <tinyalsa/asoundlib.h>
int main(int argc, char **argv)
{
	struct mixer *m = mixer_open(argc > 1 ? atoi(argv[1]) : 0);
	unsigned int i, j, n;
	if (!m) { perror("mixer_open"); return 1; }
	n = mixer_get_num_ctls(m);
	for (i = 0; i < n; i++) {
		struct mixer_ctl *c = mixer_get_ctl(m, i);
		enum mixer_ctl_type t = mixer_ctl_get_type(c);
		printf("%u\t%s\t%u\t%s\t", i, mixer_ctl_get_type_string(c),
		       mixer_ctl_get_num_values(c), mixer_ctl_get_name(c));
		if (t == MIXER_CTL_TYPE_ENUM)
			for (j = 0; j < mixer_ctl_get_num_enums(c); j++)
				printf("%s%s", j ? "|" : "", mixer_ctl_get_enum_string(c, j));
		else if (t == MIXER_CTL_TYPE_INT)
			printf("%d..%d", mixer_ctl_get_range_min(c), mixer_ctl_get_range_max(c));
		printf("\n");
	}
	mixer_close(m);
	return 0;
}
