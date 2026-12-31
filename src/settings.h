#pragma once
#include "render.h"
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Settings settings = {
    .front_light = 1,
    .side_light = 1,
    .soft_light = 1,
    .rim_light = 1,
    .bounce_light = 1,
    .shine = 1,
    .shine_size = 1,
    .reflections = 1,
    .rim_width = 1,
    .glow = 1,
    .shadows = 1,
    .shadow_softness = 1,
    .folds = 1,
    .brightness = 1,
    .contrast = 1,
    .colour = 1,
    .sharpness = 1,
    .outline = 1,
    .front_colour = 0xffffff,
    .side_colour = 0xffffff,
    .soft_colour = 0xffffff,
    .rim_colour = 0xffffff,
};

static const struct {
    const char *name;
    size_t at;
    float most, least;
} strengths[] = {
    {"front-light", offsetof(Settings, front_light), 4},
    {"side-light", offsetof(Settings, side_light), 4},
    {"soft-light", offsetof(Settings, soft_light), 4},
    {"rim-light", offsetof(Settings, rim_light), 4},
    {"bounce-light", offsetof(Settings, bounce_light), 4},
    {"shine", offsetof(Settings, shine), 4},
    {"front-turn", offsetof(Settings, front_turn), 180, -180},
    {"front-rise", offsetof(Settings, front_rise), 90, -90},
    {"shine-size", offsetof(Settings, shine_size), 4, 0.1f},
    {"reflections", offsetof(Settings, reflections), 4},
    {"rim-width", offsetof(Settings, rim_width), 4, 0.1f},
    {"glow", offsetof(Settings, glow), 4},
    {"shadows", offsetof(Settings, shadows), 1},
    {"shadow-softness", offsetof(Settings, shadow_softness), 3},
    {"underside", offsetof(Settings, underside), 1},
    {"folds", offsetof(Settings, folds), 2},
    {"brightness", offsetof(Settings, brightness), 4},
    {"contrast", offsetof(Settings, contrast), 4},
    {"colour", offsetof(Settings, colour), 4},
    {"sharpness", offsetof(Settings, sharpness), 8},
    {"outline", offsetof(Settings, outline), 4},
};

static const struct {
    const char *name;
    size_t at;
} colours[] = {
    {"front-colour", offsetof(Settings, front_colour)}, {"side-colour", offsetof(Settings, side_colour)},
    {"soft-colour", offsetof(Settings, soft_colour)},   {"rim-colour", offsetof(Settings, rim_colour)},
    {"outline-colour", offsetof(Settings, outline_colour)},
};

// gives back what is wrong or null
static const char *change_setting(const char *name, const char *value)
{
    static const char *const sizes[] = {[GAME_SIZE] = "normal", [LARGE] = "large", [HD] = "hd"};
    if (!strcmp(name, "size")) {
        for (int i = 0; i < 3; i++) {
            if (!strcmp(value, sizes[i])) return settings.size = i, NULL;
        }
        return "should be normal, large or hd";
    }
    if (!strcmp(name, "tuned")) {
        if (strcmp(value, "on") && strcmp(value, "off")) return "should be on or off";
        settings.tuned = !strcmp(value, "on");
        return 0;
    }
    for (size_t i = 0; i < sizeof colours / sizeof *colours; i++) {
        if (strcmp(name, colours[i].name)) continue;
        if (*value == '#') value++;
        if (strlen(value) != 6 || strspn(value, "0123456789abcdefABCDEF") != 6) return "should look like ff0000";
        *(unsigned *)((char *)&settings + colours[i].at) = strtoul(value, 0, 16);
        return 0;
    }
    for (size_t i = 0; i < sizeof strengths / sizeof *strengths; i++) {
        if (strcmp(name, strengths[i].name)) continue;
        const char *digits = value + (*value == '-' && strengths[i].least < 0);
        if (!*digits || strspn(digits, "0123456789.") != strlen(digits)) return "should be a number like 0.5";
        *(float *)((char *)&settings + strengths[i].at) = fmaxf(strengths[i].least, fminf(strtof(value, 0), strengths[i].most));
        return 0;
    }
    return "is not a setting";
}

static char *trim(char *text)
{
    text += strspn(text, " \t\r\n");
    size_t length = strlen(text);
    while (length && strchr(" \t\r\n", text[length - 1])) length--;
    text[length] = 0;
    return text;
}

static void read_settings(FILE *file)
{
    char line[256];
    while (fgets(line, sizeof line, file)) {
        // notepad can put a mark at the start
        char *name = trim(!strncmp(line, "\xef\xbb\xbf", 3) ? line + 3 : line), *equals = strchr(name, '=');
        if (!*name || *name == '#') continue;
        if (equals) *equals = 0;
        const char *problem = equals ? change_setting(trim(name), trim(equals + 1)) : "needs a value";
        if (problem) printf("settings.txt: %s %s\n", name, problem);
    }
}
