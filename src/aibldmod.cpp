#include "../include/aibldmod.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <io.h>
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

// The canonical member initializers own the BuildItem,
// scalar, ManagedArray, and derived virtual setup.
BuildAIModule::BuildAIModule(void* pW, int playerID) :
    AIModule("Build AI", 0x3E9, playerID, pW), buildList(), buildListLengthValue(0), numberItemsIntoBuildListValue(0) {
    this->buildList.next = &this->buildList;
    this->buildList.prev = &this->buildList;
    strcpy(this->buildListNameValue, "");
    strcpy(this->lastBuildItemRequestedValue, "None");
    strcpy(this->currentBuildItemRequestedValue, "None");
    strcpy(this->nextBuildItemRequestedValue, "None");
}

// The serialized fields, local declaration order, and name
// buffer size preserve the original constructor frame and call sequence.
BuildAIModule::BuildAIModule(int playerID, int infile) :
    AIModule("Build AI", 0x3e9, playerID, 0), buildList(), buildListLengthValue(0), numberItemsIntoBuildListValue(0) {
    int tempInt;
    int buildCap;
    int builtValue;
    int inProgressValue;
    int buildAttemptsValue;
    int terrainAdjOne;
    int skipValue;
    float zSize;
    int gameID;
    float xSize;
    float x;
    int uniqueID;
    float y;
    int buildCategory;
    float z;
    int terrainAdjTwo;
    int numberBuilds;
    float ySize;
    int numberSkipCycles;
    int typeID;
    unsigned char permanentSkip;
    int terrainSet;
    int placeOnElevation;
    int buildFrom;
    char name[257];

    this->buildList.next = &this->buildList;
    this->buildList.prev = &this->buildList;
    rge_read(infile, &this->buildListLengthValue, 4);
    rge_read(infile, &tempInt, 4);
    rge_read(infile, this->buildListNameValue, tempInt);
    this->buildListNameValue[tempInt] = 0;
    rge_read(infile, &tempInt, 4);
    rge_read(infile, this->lastBuildItemRequestedValue, tempInt);
    this->lastBuildItemRequestedValue[tempInt] = 0;
    rge_read(infile, &tempInt, 4);
    rge_read(infile, this->currentBuildItemRequestedValue, tempInt);
    this->currentBuildItemRequestedValue[tempInt] = 0;
    if (save_game_version >= 3.1f) {
        rge_read(infile, &tempInt, 4);
        rge_read(infile, this->nextBuildItemRequestedValue, tempInt);
        this->nextBuildItemRequestedValue[tempInt] = 0;
    } else {
        strcpy(this->nextBuildItemRequestedValue, "None");
    }
    rge_read(infile, &this->numberItemsIntoBuildListValue, 4);

    int i = 0;
    if (this->buildListLengthValue > 0) {
        do {
            rge_read(infile, &tempInt, 4);
            rge_read(infile, name, tempInt);
            name[tempInt] = 0;
            rge_read(infile, &typeID, 4);
            rge_read(infile, &gameID, 4);
            rge_read(infile, &uniqueID, 4);
            rge_read(infile, &x, 4);
            rge_read(infile, &y, 4);
            rge_read(infile, &z, 4);
            rge_read(infile, &xSize, 4);
            rge_read(infile, &ySize, 4);
            rge_read(infile, &zSize, 4);
            rge_read(infile, &skipValue, 4);
            rge_read(infile, &buildCategory, 4);
            rge_read(infile, &inProgressValue, 4);
            rge_read(infile, &builtValue, 4);
            rge_read(infile, &buildAttemptsValue, 4);
            rge_read(infile, &buildFrom, 4);
            rge_read(infile, &terrainSet, 4);
            rge_read(infile, &terrainAdjOne, 4);
            rge_read(infile, &terrainAdjTwo, 4);
            rge_read(infile, &placeOnElevation, 4);
            rge_read(infile, &numberBuilds, 4);
            buildCap = -1;
            if (save_game_version >= 2.2f) {
                rge_read(infile, &buildCap, 4);
            }
            rge_read(infile, &numberSkipCycles, 4);
            rge_read(infile, &permanentSkip, 1);
            BuildItem* item = new BuildItem(
                buildCategory, typeID, uniqueID, 1, 0, buildFrom, name, xSize, ySize, zSize, terrainSet, terrainAdjOne,
                terrainAdjTwo, placeOnElevation
            );
            item->setBuilt(builtValue);
            item->setInProgress(inProgressValue);
            item->setBuildAttempts(buildAttemptsValue);
            item->setSkip(skipValue);
            item->setGameID(gameID);
            item->setX(x);
            item->setY(y);
            item->setZ(z);
            item->setNumberBuilds(numberBuilds);
            item->setBuildCap(buildCap);
            item->setSkipCycles(numberSkipCycles);
            item->setPermanentSkip(permanentSkip);
            i++;
            item->next = &this->buildList;
            BuildItem* prev = this->buildList.prev;
            item->prev = prev;
            prev->next = item;
            this->buildList.prev = item;
        } while (i < this->buildListLengthValue);
    }
}

BuildAIModule::~BuildAIModule() {
    if (buildListLengthValue > 0)
        removeOldList();
}

int BuildAIModule::save(int outfile) {
    char tempString[257];
    int tempInt;
    float tempFloat;
    int tempBOOL;
    unsigned char tempBYTE;
    rge_write(outfile, &this->buildListLengthValue, 4);
    strcpy(tempString, this->buildListNameValue);
    tempInt = strlen(tempString);
    rge_write(outfile, &tempInt, 4);
    rge_write(outfile, tempString, strlen(tempString));
    strcpy(tempString, this->lastBuildItemRequestedValue);
    tempInt = strlen(tempString);
    rge_write(outfile, &tempInt, 4);
    rge_write(outfile, tempString, strlen(tempString));
    strcpy(tempString, this->currentBuildItemRequestedValue);
    tempInt = strlen(tempString);
    rge_write(outfile, &tempInt, 4);
    rge_write(outfile, tempString, strlen(tempString));
    strcpy(tempString, this->nextBuildItemRequestedValue);
    tempInt = strlen(tempString);
    rge_write(outfile, &tempInt, 4);
    rge_write(outfile, tempString, strlen(tempString));
    rge_write(outfile, &this->numberItemsIntoBuildListValue, 4);
    BuildItem* item = this->buildList.next;
    BuildItem* end = &this->buildList;
    while (item != end) {
        if (item == 0)
            return 1;
        strcpy(tempString, item->name());
        tempInt = strlen(tempString);
        rge_write(outfile, &tempInt, 4);
        rge_write(outfile, tempString, strlen(tempString));
        tempInt = item->typeID();
        rge_write(outfile, &tempInt, 4);
        tempInt = item->gameID();
        rge_write(outfile, &tempInt, 4);
        tempInt = item->uniqueID();
        rge_write(outfile, &tempInt, 4);
        tempFloat = item->x();
        rge_write(outfile, &tempFloat, 4);
        tempFloat = item->y();
        rge_write(outfile, &tempFloat, 4);
        tempFloat = item->z();
        rge_write(outfile, &tempFloat, 4);
        tempFloat = item->xSize();
        rge_write(outfile, &tempFloat, 4);
        tempFloat = item->ySize();
        rge_write(outfile, &tempFloat, 4);
        tempFloat = item->zSize();
        rge_write(outfile, &tempFloat, 4);
        tempBOOL = item->skip();
        rge_write(outfile, &tempBOOL, 4);
        tempInt = item->buildCategory();
        rge_write(outfile, &tempInt, 4);
        tempBOOL = item->inProgress();
        rge_write(outfile, &tempBOOL, 4);
        tempBOOL = item->built();
        rge_write(outfile, &tempBOOL, 4);
        tempInt = item->buildAttempts();
        rge_write(outfile, &tempInt, 4);
        tempInt = item->buildFrom();
        rge_write(outfile, &tempInt, 4);
        tempInt = item->terrainSet();
        rge_write(outfile, &tempInt, 4);
        tempInt = item->terrainAdjacency(1);
        rge_write(outfile, &tempInt, 4);
        tempInt = item->terrainAdjacency(2);
        rge_write(outfile, &tempInt, 4);
        tempBOOL = item->placeOnElevation();
        rge_write(outfile, &tempBOOL, 4);
        tempInt = item->numberBuilds();
        rge_write(outfile, &tempInt, 4);
        tempInt = item->buildCap();
        rge_write(outfile, &tempInt, 4);
        tempInt = item->skipCycles();
        rge_write(outfile, &tempInt, 4);
        tempBYTE = item->permanentSkip();
        rge_write(outfile, &tempBYTE, 1);
        item = (BuildItem*) item->next;
    }
    return 1;
}

void BuildAIModule::displayBuildList() {
    this->logCommonHistory("Build list '%s':", buildListNameValue);

    BuildItem* item = this->buildList.next;
    BuildItem* sentinel = &this->buildList;

    while (item != sentinel && item != 0) {
        if (item->built() == 1) {
            this->logCommonHistory(
                "BLT Type=%-4d %-20s gID=%-4d Cat=%d uID=%-3d inProg=%d bldAtt=%-2d skip=%d #blds=%d cap=%d bldFrom=%d permSkip=%d skipCy=%d.",
                item->typeID(), item->name(), item->gameID(), item->buildCategory(), item->uniqueID(), item->inProgress(),
                item->buildAttempts(), item->skip(), item->numberBuilds(), item->buildCap(), item->buildFrom(),
                (unsigned int) item->permanentSkip(), item->skipCycles()
            );
        } else {
            this->logCommonHistory(
                "    Type=%-4d %-20s gID=%-4d Cat=%d uID=%-3d inProg=%d bldAtt=%-2d skip=%d #blds=%d cap=%d bldFrom=%d permSkip=%d skipCy=%d.",
                item->typeID(), item->name(), item->gameID(), item->buildCategory(), item->uniqueID(), item->inProgress(),
                item->buildAttempts(), item->skip(), item->numberBuilds(), item->buildCap(), item->buildFrom(),
                (unsigned int) item->permanentSkip(), item->skipCycles()
            );
        }

        item = item->next;
    }
}

// This source retains the executable's dead NULL test against
// the in-object buildListNameValue array.
int BuildAIModule::loadBuildList(char* lName, RGE_Player* player) {
    int buildCap;
    int typeID;
    int quantity;
    int buildFrom;
    char name[64];
    char temp[256];
    FILE* fileIn;
    float xSize;
    float ySize;
    char commentTemp1;
    char buildCategoryAsChar;
    char commentTemp2;

    strncpy(this->buildListNameValue, lName, 63);
    if (strcmp(this->buildListNameValue, "NONE") == 0 || this->buildListNameValue == 0 || strlen(this->buildListNameValue) == 0) {
        goto no_build_list;
    }

    this->logCommonHistory("Trying to load build list in file '%s'.", lName);
    sprintf(temp, "%s", this->buildListNameValue);
    fileIn = fopen_case_insensitive(temp, "r");
    if (fileIn == 0) {
        this->logCommonHistory("  I cannot do it cap'n!");
        return 0;
    }

    this->logCommonHistory("  File open successful, nuking any old items.");
    if (this->buildListLengthValue > 0) {
        this->removeOldList();
    }
    this->buildListLengthValue = 0;

    while (fgets(temp, 0x100, fileIn) != 0) {
        ySize = xSize = 1.5f;
        buildCap = -1;
        sscanf(temp, " %c%c", &commentTemp1, &commentTemp2);
        if (commentTemp1 == '/' && commentTemp2 == '/') {
            continue;
        }

        // No leading space: a blank line reads '\n' and is skipped by the switch below.
        sscanf(temp, "%c%d %s %d %d ", &buildCategoryAsChar, &typeID, name, &quantity, &buildFrom);

        int buildCategory;
        switch (buildCategoryAsChar) {
            case '\n':
                continue;
            default:
                continue;
            case 'B':
                buildCategory = BUILD_CATEGORY_BUILDING;
                break;
            case 'A':
                buildCategory = BUILD_CATEGORY_BUILDING;
                sscanf(temp, "%*c%*d %*s %*d %*d %d ", &buildCap);
                break;
            case 'R':
                buildCategory = BUILD_CATEGORY_RESEARCH;
                break;
            case 'C':
                buildCategory = BUILD_CATEGORY_BLOCKING_RESEARCH;
                break;
            case 'U':
                buildCategory = BUILD_CATEGORY_UNIT;
                break;
            case 'T':
                buildCategory = BUILD_CATEGORY_UNIT;
                sscanf(temp, "%*c%*d %*s %*d %*d %d ", &buildCap);
                break;
            case 'L':
                buildCategory = BUILD_CATEGORY_LOAD_BUILD_LIST;
                break;
            case 'E':
                buildCategory = BUILD_CATEGORY_ENABLE_ATTACK;
                break;
            case 'G':
                buildCategory = BUILD_CATEGORY_GATHERER_PERCENTAGE;
                break;
        }

        if (buildCategory == BUILD_CATEGORY_BUILDING) {
            if (this->typesToIgnore.contains(typeID)) {
                goto next_line;
            }
        }

        if ((buildCategory == BUILD_CATEGORY_BUILDING || buildCategory == BUILD_CATEGORY_UNIT) && typeID >= 0
            && typeID < player->master_object_num && player->master_objects[typeID] != 0) {
            RGE_Master_Static_Object* master = player->master_objects[typeID];
            xSize = master->radius_x;
            ySize = master->radius_y;
        }
        xSize += xSize;
        ySize += ySize;

        int i;
        for (i = 0; i < quantity; ++i) {
            BuildItem* item = new BuildItem(
                buildCategory, typeID, this->buildListLengthValue, 1, 0, buildFrom, name, xSize, ySize, 0.0f, -1, -1, -1, 0
            );

            ++this->buildListLengthValue;
            item->next = &this->buildList;
            BuildItem* oldTail = this->buildList.prev;
            item->prev = oldTail;
            oldTail->next = item;
            item->setBuildCap(buildCap);
            this->buildList.prev = item;
        }

    next_line:;
    }

    fclose(fileIn);
    if (strstr(this->buildListNameValue, ".tmp") != 0) {
        unlink(this->buildListNameValue);
    }
    return 1;

no_build_list:
    if (this->buildListNameValue == 0) {
        strcpy(this->buildListNameValue, "NULL");
    }
    this->logCommonHistory("There is no build list to load.");
    return 1;
}

int BuildAIModule::buildListLength() const {
    return this->buildListLengthValue;
}

char* BuildAIModule::buildListName() {
    return this->buildListNameValue;
}

int BuildAIModule::haveBuildList() const {
    char* name = (char*) this->buildListNameValue;
    if (name != 0 && strcmp(name, "NONE") != 0 && strcmp(name, "NULL") != 0)
        return 1;
    return 0;
}

int BuildAIModule::insertItem(
    RGE_Player* player, int typeID, int quantity, int buildCategory, int buildFrom, int buildCap, int insertAfterItemNumber
) {
    if (insertAfterItemNumber > this->buildListLengthValue) {
        return 0;
    }

    BuildItem* insertAfter = this->buildList.next;
    int itemNumber = 0;
    while (insertAfter != &this->buildList && itemNumber < insertAfterItemNumber) {
        insertAfter = insertAfter->next;
        itemNumber++;
    }

    char name[64];
    float xSize;
    float ySize;
    if (buildCategory != BUILD_CATEGORY_GATHERER_PERCENTAGE) {
        RGE_Master_Static_Object* master = player->master_objects[typeID];
        if (master != 0) {
            strncpy(name, master->name, 63);
            xSize = master->radius_x + master->radius_x;
            ySize = master->radius_y + master->radius_y;
        } else {
            strncpy(name, "AddedBuildListItem", 63);
            xSize = 3.0f;
            ySize = 3.0f;
        }
    } else {
        strncpy(name, "SetGatherPercentage", 63);
        xSize = 3.0f;
        ySize = 3.0f;
    }

    int uniqueID = this->buildListLengthValue;
    for (int i = 0; i < quantity; i++) {
        BuildItem* item =
            new BuildItem(buildCategory, typeID, uniqueID, 1, 0, buildFrom, name, xSize, ySize, 1.0f, -1, -1, -1, 0);
        if (item == 0) {
            return 0;
        }

        item->setBuilt(0);
        item->setInProgress(0);
        item->setBuildAttempts(0);
        item->setSkip(0);
        item->setGameID(-1);
        item->setX(-1.0f);
        item->setY(-1.0f);
        item->setZ(-1.0f);
        item->setNumberBuilds(0);
        item->setBuildCap(buildCap);
        item->setSkipCycles(0);
        item->setPermanentSkip(0);

        item->prev = insertAfter;
        item->next = insertAfter->next;
        uniqueID++;
        item->next->prev = item;
        insertAfter->next = item;
        this->buildListLengthValue++;
    }

    return 1;
}

int BuildAIModule::numberItemsBuilt(void) const {
    const BuildItem* current = this->buildList.next;
    const BuildItem* end = &this->buildList;
    int count = 0;
    while (current != end && current != 0) {
        if (current->built() == 1) {
            count++;
        }
        current = current->next;
    }
    return count;
}

int BuildAIModule::numberItemsInProgress(void) const {
    const BuildItem* current = this->buildList.next;
    const BuildItem* end = &this->buildList;
    int count = 0;
    while (current != end && current != 0) {
        if (current->inProgress() == 1) {
            count++;
        }
        current = current->next;
    }
    return count;
}

int BuildAIModule::numberItemsBuiltOrInProgress(void) const {
    const BuildItem* item = this->buildList.next;
    const BuildItem* end = &this->buildList;
    int count = 0;

    while (item != end && item != 0) {
        if (item->inProgress() == 1 || item->built() == 1) {
            count++;
        }
        item = item->next;
    }

    return count;
}

int BuildAIModule::numberItemsIntoBuildList() const {
    return this->numberItemsIntoBuildListValue;
}

char* BuildAIModule::lastBuildItemRequested() const {
    return (char*) this->lastBuildItemRequestedValue;
}

char* BuildAIModule::currentBuildItemRequested() const {
    return (char*) this->currentBuildItemRequestedValue;
}

char* BuildAIModule::nextBuildItemRequested() const {
    return (char*) this->nextBuildItemRequestedValue;
}

int BuildAIModule::numberItemsOfType(int type, int category) {
    BuildItem* cur = this->buildList.next;
    int count = 0;
    BuildItem* sentinel = &this->buildList;
    while (cur != sentinel && cur != 0) {
        if (cur->typeID() == type && cur->buildCategory() == category) {
            count++;
        }
        cur = cur->next;
    }
    return count;
}

int BuildAIModule::numberBuiltItemsOfType(int type, int category) {
    BuildItem* item = this->buildList.next;
    BuildItem* sentinel = &this->buildList;
    int count = 0;

    while (item != sentinel && item != 0) {
        if (item->typeID() == type && item->buildCategory() == category && item->built() == 1) {
            ++count;
        }
        item = item->next;
    }

    return count;
}

int BuildAIModule::numberUnbuiltItemsOfType(int type, int category) {
    BuildItem* item = this->buildList.next;
    BuildItem* sentinel = &this->buildList;
    int count = 0;

    while (item != sentinel && item != 0) {
        if (item->typeID() == type && item->buildCategory() == category && item->built() == 0) {
            ++count;
        }
        item = item->next;
    }

    return count;
}

int BuildAIModule::numberBuiltOrInProgressItemsOfType(int type, int category) {
    int count = 0;
    BuildItem* item = this->buildList.next;
    BuildItem* end = &this->buildList;

    while (item != end && item != 0) {
        if (item->typeID() == type && item->buildCategory() == category && (item->built() == 1 || item->inProgress() == 1)) {
            ++count;
        }
        item = item->next;
    }

    return count;
}

int BuildAIModule::numberInProgressItemsOfType(int type, int category) {
    BuildItem* item = this->buildList.next;
    BuildItem* sentinel = &this->buildList;
    int count = 0;

    while (item != sentinel && item != 0) {
        if (item->typeID() == type && item->buildCategory() == category && item->inProgress() == 1) {
            ++count;
        }
        item = item->next;
    }

    return count;
}

void BuildAIModule::removeOldList(void) {
    BuildItem* current = this->buildList.next;
    BuildItem* end = &this->buildList;

    while (current != end && current != 0) {
        BuildItem* next = current->next;
        delete current;
        current = next;
    }

    this->buildList.next = end;
    this->buildList.prev = end;
    this->buildListLengthValue = 0;
}

BuildItem* BuildAIModule::anyBuildListItem(int id, int checkBuilt, int buildStatus) {
    BuildItem* item = this->buildList.next;
    BuildItem* sentinel = &this->buildList;

    while (item != sentinel && item != 0) {
        if (item->typeID() == id) {
            if (checkBuilt == 0) {
                return item;
            }
            if (checkBuilt == 1) {
                if (item->built() == buildStatus) {
                    return item;
                }
            }
        }
        item = item->next;
    }

    return 0;
}

// The original checks the sentinel before loading the id.
BuildItem* BuildAIModule::specificBuildListItem(int id) {
    BuildItem* item = this->buildList.next;
    if (item == &this->buildList)
        return 0;

    int saveID = id;
    while (item != &this->buildList) {
        if (item == 0)
            return 0;
        if (item->uniqueID() == saveID)
            return item;
        item = item->next;
    }
    return 0;
}
```[cite: 25]

---

### 2. `aiconmod.cpp`

```cpp
#include "../include/aiconmod.h"
#include <io.h>
#include <stdio.h>
#include <string.h>
#include <dirent.h>
#include <strings.h>

#include "../include/rge_fio.h"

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

union IntFloat {
    int i;
    float f;
};

ConstructionAIModule::ConstructionAIModule(void* pW, int playerID) :
    AIModule("ConAI", 0x3EA, playerID, pW), numberConstructionLotsValue(0), constructionLots(),
    numberRandomConstructionLotsValue(0), randomConstructionLots(), xReferencePointValue(-1.0f), yReferencePointValue(-1.0f),
    zReferencePointValue(-1.0f), mapXSizeValue(-1), mapYSizeValue(-1), lastPlacementReturnCodeValue(PlacementOk) {
    this->constructionLots.next = &this->constructionLots;
    this->constructionLots.prev = &this->constructionLots;
    this->randomConstructionLots.next = &this->randomConstructionLots;
    this->randomConstructionLots.prev = &this->randomConstructionLots;

    strcpy(this->constructionPlanNameValue, "");
}

// Typed wire locals preserve the original serialized read order and raw bits.
ConstructionAIModule::ConstructionAIModule(int playerID, int infile) :
    AIModule("ConAI", 0x3ea, playerID, 0), numberConstructionLotsValue(0), constructionLots(),
    numberRandomConstructionLotsValue(0), randomConstructionLots(), xReferencePointValue(-1.0f), yReferencePointValue(-1.0f),
    zReferencePointValue(-1.0f), mapXSizeValue(-1), mapYSizeValue(-1), lastPlacementReturnCodeValue(PlacementOk) {
    char name[257];
    IntFloat x;
    int i;
    ConstructionItem* item;
    ConstructionItem* prev;

    this->constructionLots.next = &this->constructionLots;
    this->constructionLots.prev = &this->constructionLots;
    this->randomConstructionLots.next = &this->randomConstructionLots;
    this->randomConstructionLots.prev = &this->randomConstructionLots;

    rge_read(infile, &this->numberConstructionLotsValue, 4);
    rge_read(infile, &x.i, 4);
    rge_read(infile, this->constructionPlanNameValue, x.i);
    this->constructionPlanNameValue[x.i] = 0;
    rge_read(infile, &this->xReferencePointValue, 4);
    rge_read(infile, &this->yReferencePointValue, 4);
    rge_read(infile, &this->zReferencePointValue, 4);
    rge_read(infile, &this->mapXSizeValue, 4);
    rge_read(infile, &this->mapYSizeValue, 4);

    for (i = 0; i < this->numberConstructionLotsValue; i++) {
        IntFloat y, z, uniqueID, xSize, buildAttempts, ySize, inProgress, zSize;
        IntFloat skip;
        int typeID;
        int built;
        IntFloat gameID, i_value;

        rge_read(infile, &x.i, 4);
        rge_read(infile, name, x.i);
        name[x.i] = 0;
        rge_read(infile, &typeID, 4);
        rge_read(infile, &inProgress.i, 4);
        rge_read(infile, &skip.i, 4);
        rge_read(infile, &y.f, 4);
        rge_read(infile, &zSize.f, 4);
        rge_read(infile, &gameID.i, 4);
        rge_read(infile, &ySize.f, 4);
        rge_read(infile, &i_value.i, 4);
        rge_read(infile, &xSize.f, 4);
        rge_read(infile, &built, 4);
        rge_read(infile, &z.f, 4);
        rge_read(infile, &uniqueID.i, 4);
        rge_read(infile, &buildAttempts.i, 4);
        item = new ConstructionItem(y.f, zSize.f, gameID.f, ySize.f, i_value.f, xSize.f, typeID, name);
        item->setInProgress(z.i);
        item->setBuilt(uniqueID.i);
        item->setBuildAttempts(buildAttempts.i);
        item->setGameID(inProgress.i);
        item->setUniqueID(skip.i);
        item->setSkip(built);
        item->next = &this->constructionLots;
        prev = this->constructionLots.prev;
        item->prev = prev;
        prev->next = item;
        this->constructionLots.prev = item;
    }

    rge_read(infile, &this->numberRandomConstructionLotsValue, 4);
    for (i = 0; i < this->numberRandomConstructionLotsValue; i++) {
        IntFloat y, z, uniqueID, xSize, buildAttempts, ySize, inProgress, zSize;
        IntFloat skip;
        int typeID;
        int built;
        IntFloat gameID, i_value;

        rge_read(infile, &x.i, 4);
        rge_read(infile, name, x.i);
        name[x.i] = 0;
        rge_read(infile, &built, 4);
        rge_read(infile, &i_value.i, 4);
        rge_read(infile, &xSize.i, 4);
        rge_read(infile, &y.f, 4);
        rge_read(infile, &z.f, 4);
        rge_read(infile, &uniqueID.i, 4);
        rge_read(infile, &buildAttempts.i, 4);
        rge_read(infile, &inProgress.i, 4);
        rge_read(infile, &skip.i, 4);
        rge_read(infile, &typeID, 4);
        rge_read(infile, &zSize.i, 4);
        rge_read(infile, &gameID.i, 4);
        rge_read(infile, &ySize.i, 4);
        item = new ConstructionItem(y.f, z.f, uniqueID.f, buildAttempts.f, inProgress.f, skip.f, built, name);
        item->setInProgress(zSize.i);
        item->setBuilt(gameID.i);
        item->setBuildAttempts(ySize.i);
        item->setGameID(i_value.i);
        item->setUniqueID(xSize.i);
        item->setSkip(typeID);
        item->next = &this->randomConstructionLots;
        prev = this->randomConstructionLots.prev;
        item->prev = prev;
        prev->next = item;
        this->randomConstructionLots.prev = item;
    }
}

ConstructionAIModule::~ConstructionAIModule() {
    if (this->numberConstructionLotsValue > 0) {
        removeOldLots();
    }
}

// boundaries, memory effects, fault order, and return value are preserved.
int ConstructionAIModule::save(int outfile) {
    char tempString[257];
    int tempInt;
    int tempBOOL;
    float tempFloat;
    ConstructionItem* item;

    rge_write(outfile, (void*) &this->numberConstructionLotsValue, 4);
    strcpy(tempString, this->constructionPlanNameValue);
    tempInt = strlen(tempString);
    rge_write(outfile, &tempInt, 4);
    rge_write(outfile, tempString, strlen(tempString));
    rge_write(outfile, (void*) &this->xReferencePointValue, 4);
    rge_write(outfile, (void*) &this->yReferencePointValue, 4);
    rge_write(outfile, (void*) &this->zReferencePointValue, 4);
    rge_write(outfile, (void*) &this->mapXSizeValue, 4);
    rge_write(outfile, (void*) &this->mapYSizeValue, 4);

    for (item = this->constructionLots.next; item != &this->constructionLots && item != 0; item = item->next) {
        strcpy(tempString, item->name());
        tempInt = strlen(tempString);
        rge_write(outfile, &tempInt, 4);
        rge_write(outfile, tempString, tempInt);
        tempInt = item->typeID();
        rge_write(outfile, &tempInt, 4);
        tempInt = item->gameID();
        rge_write(outfile, &tempInt, 4);
        tempInt = item->uniqueID();
        rge_write(outfile, &tempInt, 4);
        tempFloat = item->x();
        rge_write(outfile, &tempFloat, 4);
        tempFloat = item->y();
        rge_write(outfile, &tempFloat, 4);
        tempFloat = item->z();
        rge_write(outfile, &tempFloat, 4);
        tempFloat = item->xSize();
        rge_write(outfile, &tempFloat, 4);
        tempFloat = item->ySize();
        rge_write(outfile, &tempFloat, 4);
        tempFloat = item->zSize();
        rge_write(outfile, &tempFloat, 4);
        tempBOOL = item->skip();
        rge_write(outfile, &tempBOOL, 4);
        tempBOOL = item->inProgress();
        rge_write(outfile, &tempBOOL, 4);
        tempBOOL = item->built();
        rge_write(outfile, &tempBOOL, 4);
        tempBOOL = item->buildAttempts();
        rge_write(outfile, &tempBOOL, 4);
    }

    rge_write(outfile, (void*) &this->numberRandomConstructionLotsValue, 4);
    for (item = this->randomConstructionLots.next; item != &this->randomConstructionLots && item != 0; item = item->next) {
        strcpy(tempString, item->name());
        tempInt = strlen(tempString);
        rge_write(outfile, &tempInt, 4);
        rge_write(outfile, tempString, tempInt);
        tempInt = item->typeID();
        rge_write(outfile, &tempInt, 4);
        tempInt = item->gameID();
        rge_write(outfile, &tempInt, 4);
        tempInt = item->uniqueID();
        rge_write(outfile, &tempInt, 4);
        tempFloat = item->x();
        rge_write(outfile, &tempFloat, 4);
        tempFloat = item->y();
        rge_write(outfile, &tempFloat, 4);
        tempFloat = item->z();
        rge_write(outfile, &tempFloat, 4);
        tempFloat = item->xSize();
        rge_write(outfile, &tempFloat, 4);
        tempFloat = item->ySize();
        rge_write(outfile, &tempFloat, 4);
        tempFloat = item->zSize();
        rge_write(outfile, &tempFloat, 4);
        tempBOOL = item->skip();
        rge_write(outfile, &tempBOOL, 4);
        tempBOOL = item->inProgress();
        rge_write(outfile, &tempBOOL, 4);
        tempBOOL = item->built();
        rge_write(outfile, &tempBOOL, 4);
        tempBOOL = item->buildAttempts();
        rge_write(outfile, &tempBOOL, 4);
    }
    return 1;
}

int ConstructionAIModule::loadConstructionPlan(char* pName, int mXSize, int mYSize, float xRef, float yRef, float zRef) {
    char commentTemp1;
    char commentTemp2;
    float unused_y;
    float y;
    float x;
    float z;
    float zSize;
    int id;
    float xSize;
    float ySize;
    char name[60];
    char temp[260];
    FILE* fp;
    char* plan;
    char* saved_plan;

    this->setReferencePoint(mXSize, mYSize, xRef, yRef, zRef);
    if (this->numberConstructionLotsValue > 0) {
        this->removeOldLots();
    }

    plan = this->constructionPlanNameValue;
    saved_plan = plan;
    strncpy(plan, pName, 63);

    if (strcmp(plan, "NONE") == 0 || plan == 0) {
        if (plan == 0) {
            strcpy(plan, "NULL");
        }
        this->logCommonHistory("There is no construction plan to load.");
        return 1;
    }

    this->logCommonHistory("Loading construction plan in file '%s'.", pName);
    sprintf(temp + 4, "%s", plan);
    fp = fopen_case_insensitive(temp + 4, "r");
    if (fp == 0) {
        return 0;
    }

    while (fgets(temp + 4, 0x100, fp) != 0) {
        sscanf(temp + 4, " %c%c", &commentTemp1, &commentTemp2);
        if (commentTemp1 != '/' || commentTemp2 != '/') {
            sscanf(temp + 4, "%f %f %f %f %f %f %d %s ", &x, &y, &z, &xSize, &ySize, &zSize, &id, name);
            x = this->xReferencePointValue + x;
            y = this->yReferencePointValue + y;
            z = this->zReferencePointValue + z;
            if (this->lot(x, y) == 0) {
                ConstructionItem* item;
                ConstructionItem* prev;
                item = new ConstructionItem(x, y, z, xSize, ySize, zSize, id, name);
                item->next = &this->constructionLots;
                prev = this->constructionLots.prev;
                item->prev = prev;
                prev->next = item;
                this->constructionLots.prev = item;
                this->numberConstructionLotsValue++;
            }
        }
    }
    plan = saved_plan;

    fclose(fp);
    if (strstr(plan, ".tmp") != 0) {
        _unlink(plan);
    }
    return 1;
}

char* ConstructionAIModule::constructionPlanName() {
    return this->constructionPlanNameValue;
}

// predicates, list edits, calls, cleanup, and 495-byte boundary are preserved.
void ConstructionAIModule::setReferencePoint(int mXSize, int mYSize, float x, float y, float z) {
    this->mapXSizeValue = mXSize;
    this->mapYSizeValue = mYSize;
    this->xReferencePointValue = x;
    this->yReferencePointValue = y;
    this->zReferencePointValue = z;

    if (x <= 0.0 || y <= 0.0 || (float) mXSize <= x || (float) mYSize <= y) {
        this->removeOldLots();
        return;
    }

    ConstructionItem* item = this->constructionLots.next;
    ConstructionItem* end = &this->constructionLots;
    while (item != end && item != 0) {
        item->setX(item->x() + x);
        item->setY(item->y() + y);
        item->setZ(item->z() + z);

        if (item->x() - item->xSize() * 0.5f < 0.0f || item->y() - item->ySize() * 0.5f < 0.0f
            || item->x() - item->xSize() * -0.5f > (float) (this->mapXSizeValue - 1)
            || item->y() - item->ySize() * -0.5f > (float) (this->mapYSizeValue - 1)) {
            this->numberConstructionLotsValue--;
            ConstructionItem* next = item->next;
            item->prev->next = next;
            item->next->prev = item->prev;
            delete item;
            item = next;
        } else {
            item = item->next;
        }
    }
}

float ConstructionAIModule::xReferencePoint() {
    return this->xReferencePointValue;
}

float ConstructionAIModule::yReferencePoint() {
    return this->yReferencePointValue;
}

// The parameter and result are unused in this shipped base implementation.
ConstructionItem* ConstructionAIModule::placeStructure(BuildItem* bi) {
    return 0;
}

ConstructionAIModule::PlacementResult ConstructionAIModule::lastPlacementReturnCode() {
    return this->lastPlacementReturnCodeValue;
}

void ConstructionAIModule::setBuilt(ConstructionItem* ci, int v) {
    ConstructionItem* current;
    ConstructionItem* end;
    ConstructionItem* target = ci;

    current = this->constructionLots.next;
    end = &this->constructionLots;
    while (current != end) {
        if (current == 0) {
            break;
        }
        if (operator==(*current, *target)) {
            current->setBuilt(v);
            return;
        }
        current = current->next;
    }
}

int ConstructionAIModule::unplaceStructure(ConstructionItem* ci, int decBA) {
    ConstructionItem* current;
    ConstructionItem* end;
    ConstructionItem* target = ci;
    int oldID;

    current = this->constructionLots.next;
    end = &this->constructionLots;
    while (current != end) {
        if (current == 0) {
            break;
        }
        if (operator==(*current, *target)) {
            current->setInProgress(0);
            current->setBuilt(0);
            oldID = current->uniqueID();
            current->setUniqueID(-1);
            if (decBA == 1) {
                current->decrementBuildAttempts();
            }
            return oldID;
        }
        current = current->next;
    }
    return -1;
}

int ConstructionAIModule::unplaceStructure(float x, float y, int decBA) {
    int id;
    ConstructionItem* item;

    item = this->constructionLots.next;
    while (item != &this->constructionLots) {
        if (item == 0) {
            return -1;
        }
        if (item->x() == x && item->y() == y) {
            item->setInProgress(0);
            item->setBuilt(0);
            id = item->uniqueID();
            item->setUniqueID(-1);
            if (decBA == 1) {
                item->decrementBuildAttempts();
            }
            return id;
        }
        item = item->next;
    }
    return -1;
}

void ConstructionAIModule::decrementBuildAttempts(float x, float y, int n) {
    ConstructionItem* item = this->lot(x, y);
    if (item != 0) {
        for (; n > 0; n--) {
            item->decrementBuildAttempts();
        }
    }
}

void ConstructionAIModule::incrementBuildAttempts(float x, float y, int n) {
    ConstructionItem* item = this->lot(x, y);
    if (item != 0) {
        for (; n > 0; n--) {
            item->incrementBuildAttempts();
        }
    }
}

ConstructionItem* ConstructionAIModule::lot(float x, float y) {
    ConstructionItem* p = this->constructionLots.next;

    while (p != &this->constructionLots && p != 0) {
        if (p->x() == x && p->y() == y)
            return p;
        p = p->next;
    }

    p = this->randomConstructionLots.next;

    while (p != &this->randomConstructionLots && p != 0) {
        if (p->x() == x && p->y() == y)
            return p;
        p = p->next;
    }

    return 0;
}

ConstructionItem* ConstructionAIModule::randomLot(float x, float y) {
    ConstructionItem* cur = this->randomConstructionLots.next;
    while (cur != &this->randomConstructionLots && cur != 0) {
        if (cur->x() == x && cur->y() == y) {
            return cur;
        }
        cur = cur->next;
    }
    return 0;
}

void ConstructionAIModule::removeOldLots(void) {
    ConstructionItem* item = this->constructionLots.next;
    ConstructionItem* end = &this->constructionLots;

    while (item != end && item != 0) {
        ConstructionItem* next = item->next;
        delete item;
        item = next;
    }

    this->constructionLots.next = end;
    this->constructionLots.prev = end;
    this->numberConstructionLotsValue = 0;
}
```[cite: 26]

---

### 3. `taicrule.cpp`

```cpp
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
```[cite: 27]

Sau khi thay cả 3 file và build lại WASM, bạn mở **F12 → Console** khi vào trận đấu với Computer để xem các dòng log `[AI-DEBUG]`. Nếu thấy `NOT FOUND`, gửi dòng log đó lên đây để mình kiểm tra tiếp đường dẫn trong `index.data`.
