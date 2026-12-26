
#include "../include/taicrule.h"
#include "../include/game_globals.h"
#include <string.h>
#include <stdio.h>
#include <dirent.h>
#include <strings.h>

static FILE* fopen_case_insensitive(const char* raw_path, const char* mode) {
    if (!raw_path || !raw_path[0]) return NULL;

    char path[512];
    strncpy(path, raw_path, sizeof(path) - 1);
    path[sizeof(path) - 1] = '\0';
    for (char* p = path; *p; ++p) {
        if (*p == '\\') *p = '/';
    }

    FILE* f = fopen(path, mode);
    if (f) return f;

    char dir_path[512] = ".";
    char file_name[256] = "";
    char* last_slash = strrchr(path, '/');
    if (last_slash) {
        size_t dir_len = last_slash - path;
        if (dir_len == 0) strcpy(dir_path, "/");
        else {
            strncpy(dir_path, path, dir_len);
            dir_path[dir_len] = '\0';
        }
        strncpy(file_name, last_slash + 1, sizeof(file_name) - 1);
        file_name[sizeof(file_name) - 1] = '\0';
    } else {
        strncpy(file_name, path, sizeof(file_name) - 1);
        file_name[sizeof(file_name) - 1] = '\0';
    }

    DIR* dir = opendir(dir_path);
    if (!dir) {
        printf("[AI-DEBUG] FAILED opendir('%s') for '%s'\n", dir_path, path);
        return NULL;
    }

    struct dirent* entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strcasecmp(entry->d_name, file_name) == 0) {
            char resolved[768];
            if (strcmp(dir_path, "/") == 0) snprintf(resolved, sizeof(resolved), "/%s", entry->d_name);
            else snprintf(resolved, sizeof(resolved), "%s/%s", dir_path, entry->d_name);
            closedir(dir);
            FILE* rf = fopen(resolved, mode);
            printf("[AI-DEBUG] RESOLVED '%s' -> '%s' (%s)\n", path, resolved, rf ? "OK" : "FAIL");
            return rf;
        }
    }
    closedir(dir);
    printf("[AI-DEBUG] NOT FOUND '%s' in '%s'\n", file_name, dir_path);
    return NULL;
}


CombatRuleSystem::CombatRuleSystem() {
}

CombatRuleSystem::~CombatRuleSystem() {
}

int CombatRuleSystem::loadRules(char* rName) {
    char temp[256];
    FILE* f;
    int unitIndex, targetUnitType, rating;
    char commentTemp1, commentTemp2;

    if (strcmp(rName, "NONE") == 0 || !rName) {
        return 0;
    }

    sprintf(temp, "%s", rName);
    f = fopen_case_insensitive(temp, "r");
    if (!f)
        return 0;

    memset(ratingValue, '2', 2500);

    while (fgets(temp, 256, f)) {
        sscanf(temp, "%c%c", &commentTemp1, &commentTemp2);
        if (commentTemp1 == '/' && commentTemp2 == '/')
            continue;
        sscanf(temp, "%d %d %d ", &rating, &unitIndex, &targetUnitType);
        if (rating < 0 || rating >= 50)
            continue;
        ratingValue[unitIndex + rating * 50] = (char) targetUnitType;
    }

    fclose(f);
    if (strstr(rName, ".tmp"))
        unlink(rName);
    return 1;
}

int CombatRuleSystem::bestUnitTypeToAttack(int tType) {
    return -1;
}

int CombatRuleSystem::bestUnitTypeToDefendAgainst(int tType) {
    return -1;
}
