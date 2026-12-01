/*
 * SPDX-FileCopyrightText: 2026 R5OS Contributors
 * SPDX-License-Identifier: MIT
 */
#ifndef VK_R5_H
#define VK_R5_H

#include <stdio.h>

typedef struct {
	FILE* log_fp;
} vkwstate_t;

extern vkwstate_t vkw_state;

#endif /* VK_R5_H */
