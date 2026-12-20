#include <stddef.h>

#include "browse_screen.h"
#include "core/i18n.h"
#include "hal/audio.h"

static const char STAR[] = "\xE2\x98\x85";

static const char *up_next_message(PlayerUpNextResult result, bool next)
{
    switch (result) {
    case PLAYER_UP_NEXT_ADDED:
        return i18n_text(next ? STR_MENU_PLAYING_NEXT : STR_MENU_ADDED_TO_UP_NEXT);
    case PLAYER_UP_NEXT_STARTED:
        return i18n_text(STR_BT_PLAYING);
    case PLAYER_UP_NEXT_FULL:
        return i18n_text(STR_MENU_UP_NEXT_FULL);
    case PLAYER_UP_NEXT_FAILED:
        break;
    }
    return i18n_text(STR_MENU_COULDNT_PLAY);
}

static uint32_t collect_tracks(RowMenu *menu)
{
    if (menu->item.kind == BROWSE_ITEM_TRACK) {
        menu->tracks[0] = menu->item.index;
        return 1;
    }
    BrowseQuery songs;
    if (!browse_child(menu->parent, menu->item, &songs)) {
        return 0;
    }
    if (songs.kind == BROWSE_FOLDER) {
        songs = browse_folder_tracks(songs);
    }
    const Library *library = menu->pool->config.library;
    uint32_t total = browse_count(library, songs);
    uint32_t found = 0;
    for (uint32_t position = 0; position < total && found <= UP_NEXT_CAPACITY; position++) {
        BrowseItem item;
        if (browse_item(library, songs, position, &item) && item.kind == BROWSE_ITEM_TRACK) {
            menu->tracks[found++] = item.index;
        }
        hal_audio_service();
    }
    return found;
}

static ScreenAction queue_row(RowMenu *menu, bool next)
{
    Player *player = menu->pool->config.player;
    uint32_t count = collect_tracks(menu);
    PlayerUpNextResult result = player_queue_tracks(player, menu->tracks, count, next);
    if (menu->pool->config.toast != NULL) {
        toast_show(menu->pool->config.toast, up_next_message(result, next), menu->now_ms);
    }
    return screen_action_pop();
}

static ScreenAction play_row_next(void *context)
{
    return queue_row(context, true);
}

static ScreenAction add_row_to_up_next(void *context)
{
    return queue_row(context, false);
}

static const char *favorite_mark(const void *context)
{
    const RowMenu *menu = context;
    const FavoritesStore *store = menu->pool->config.favorites;
    bool marked = menu->item.kind == BROWSE_ITEM_FOLDER
                      ? favorites_store_contains_folder(store, menu->item.index)
                      : favorites_store_contains_album(store, menu->item.index);
    return marked ? STAR : "";
}

static ScreenAction toggle_row_favorite(void *context)
{
    RowMenu *menu = context;
    FavoritesStore *store = menu->pool->config.favorites;
    FavoriteResult result = menu->item.kind == BROWSE_ITEM_FOLDER
                                ? favorites_store_toggle_folder(store, menu->item.index)
                                : favorites_store_toggle_album(store, menu->item.index);
    if (menu->pool->config.toast != NULL) {
        toast_show(menu->pool->config.toast, favorites_store_message(result), menu->now_ms);
    }
    return screen_action_pop();
}

static ScreenAction go_to(RowMenu *menu, BrowseItem target)
{
    BrowseQuery child;
    if (!browse_child(browse_root_query(BROWSE_ALBUMS), target, &child)) {
        return screen_action_none();
    }
    Screen *screen = browse_pool_open(menu->pool, menu->level, child);
    return screen != NULL ? screen_action_replace(screen) : screen_action_none();
}

static ScreenAction go_to_album(void *context)
{
    RowMenu *menu = context;
    BrowseItem album = {.kind = BROWSE_ITEM_ALBUM, .group = LIBRARY_ALBUMS, .index = menu->album};
    return go_to(menu, album);
}

static ScreenAction go_to_artist(void *context)
{
    RowMenu *menu = context;
    BrowseItem artist = {
        .kind = BROWSE_ITEM_GROUP, .group = menu->artist_section, .index = menu->artist};
    return go_to(menu, artist);
}

static void add_item(RowMenu *menu, int *count, StringId label,
                     ScreenAction (*select)(void *context))
{
    menu->items[(*count)++] =
        (MenuItem){.label = i18n_text(label), .select = select, .context = menu};
}

static void find_links(RowMenu *menu)
{
    const Library *library = menu->pool->config.library;
    menu->album = LIBRARY_NONE;
    menu->artist = LIBRARY_NONE;
    LibraryTrack track;
    LibraryAlbum album;
    if (menu->item.kind == BROWSE_ITEM_TRACK &&
        library_read_track(library, menu->item.index, &track)) {
        menu->album = track.album;
        menu->artist = track.artist;
        menu->artist_section = LIBRARY_ARTISTS;
    } else if (menu->item.kind == BROWSE_ITEM_ALBUM &&
               library_read_album(library, menu->item.index, &album)) {
        menu->album = menu->item.index;
        menu->artist = album.album_artist;
        menu->artist_section = LIBRARY_ALBUM_ARTISTS;
    }
}

ScreenAction browse_row_menu(BrowsePool *pool, BrowseRowTarget target, uint32_t now_ms)
{
    RowMenu *menu = &pool->row_menu;
    menu->pool = pool;
    menu->parent = target.parent;
    menu->item = target.item;
    menu->level = target.level;
    menu->now_ms = now_ms;
    char detail[BROWSE_DETAIL_CAPACITY];
    BrowseText text = {menu->title, sizeof menu->title, detail, sizeof detail};
    menu->title[0] = '\0';
    browse_item_text(pool->config.library, target.parent, target.item, text);

    int count = 0;
    add_item(menu, &count, STR_MENU_PLAY_NEXT, play_row_next);
    add_item(menu, &count, STR_MENU_ADD_TO_UP_NEXT, add_row_to_up_next);
    bool folder = target.item.kind == BROWSE_ITEM_FOLDER;
    if (pool->config.favorites != NULL && target.item.kind != BROWSE_ITEM_TRACK) {
        add_item(menu, &count, folder ? STR_MENU_PLAYLISTS : STR_MENU_FAVORITES,
                 toggle_row_favorite);
        menu->items[count - 1].value = favorite_mark;
        menu->items[count - 1].shown_context = NULL;
    }
    if (target.shelf == SPOKEN_NONE && target.level < BROWSE_DEPTH) {
        find_links(menu);
        if (menu->album != LIBRARY_NONE) {
            add_item(menu, &count, STR_SETTINGS_ALBUM, go_to_album);
            menu->items[count - 1].opens = true;
        }
        if (menu->artist != LIBRARY_NONE) {
            add_item(menu, &count, STR_MENU_ARTISTS, go_to_artist);
            menu->items[count - 1].opens = true;
        }
    }
    MenuConfig config = {.title = menu->title,
                         .items = menu->items,
                         .item_count = count,
                         .theme = pool->config.theme};
    return screen_action_push(menu_screen_init(&menu->menu, config));
}
