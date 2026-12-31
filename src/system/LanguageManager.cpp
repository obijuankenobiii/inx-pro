#include "LanguageManager.h"

#include <SDCardManager.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>
#include <vector>

#include "Epub/PsramAllocator.h"
#include "state/SystemSetting.h"
#include "util/SdIoMutex.h"

namespace {

struct Translation {
  EpubPsramString key;
  EpubPsramString value;

  Translation() = default;
  Translation(const std::string& keyIn, const std::string& valueIn) : key(keyIn.c_str()), value(valueIn.c_str()) {}
};

using TranslationVector = std::vector<Translation, EpubPsramAllocator<Translation>>;

TranslationVector translations;
std::string activeCode;
std::string activeName;
std::string bookCode;
bool initialized = false;

struct FallbackKey {
  const char* text;
  const char* key;
};



constexpr FallbackKey kFallbackKeys[] = {
    {"Home", "nav.home"},
    {"Library", "nav.library"},
    {"Background", "widget.background"},
    {"Label", "widget.label"},
    {"No books", "widget.no_books"},
    {"Search", "nav.search"},
    {"Apps", "nav.apps"},
    {"Settings", "nav.settings"},
    {"Sync", "nav.sync"},
    {"Statistics", "nav.statistics"},
    {"Recent", "nav.recent"},
    {"Reader", "nav.reader"},
    {"System", "nav.system"},
    {"Device", "nav.device"},
    {"Device", "nav.device_management"},
    {"Language", "nav.language"},
    {"Presets", "nav.presets"},
    {"Updating", "status.updating"},
    {"Updating...", "status.updating_ellipsis"},
    {"Updating", "status.updating_layout"},
    {"Not enough memory for sync - please retry", "status.not_enough_memory_for_sync_-_please_retry"},
    {"Font", "menu.font_manager"},
    {"Language", "menu.language_manager"},
    {"System font", "settings.system_font"},
    {"Sidebar Menu", "settings.sidebar_menu"},
    {"Description", "home.description"},
    {"No description available", "home.no_description"},
    {"CBZ / CBR to XTC", "plugin.xtc_converter"},
    {"Convert comic archives in the browser and upload XTC files.", "plugin.xtc_converter_description"},
    {"Wallpaper", "sleep.wallpaper"},
    {"Book Cover", "sleep.book_cover"},
    {"Book cover", "sleep.book_cover"},
    {"Layout Builder", "settings.layout_builder"},
    {"Choose widget", "settings.choose_widget"},
    {"Choose widgets", "settings.choose_widgets"},
    {"Add widget +", "settings.add_widget"},
    {"Add widget", "settings.add_widget_plain"},
    {"Recent Carousel", "widget.recent_carousel"},
    {"Favorite Carousel", "widget.favorite_carousel"},
    {"Reading Heatmap", "widget.reading_heatmap"},
    {"Streaks", "widget.streaks"},
    {"Button & Gestures", "settings.button_gestures"},
    {"Quick Actions", "settings.quick_actions"},
    {"Gestures", "settings.gestures"},
    {"Haptics", "settings.haptics"},
    {"Page Turns", "settings.haptics_page_turns"},
    {"New Chapters", "settings.haptics_new_chapters"},
    {"Look up mode", "settings.haptics_lookup_mode"},
    {"Power", "settings.power"},
    {"Up", "settings.up"},
    {"Down", "settings.down"},
    {"Side Up", "settings.side_up"},
    {"Side Down", "settings.side_down"},
    {"Left", "settings.left"},
    {"Right", "settings.right"},
    {"Up (Short)", "settings.up_short"},
    {"Down (Short)", "settings.down_short"},
    {"Left (Short)", "settings.left_short"},
    {"Right (Short)", "settings.right_short"},
    {"Up (Long)", "settings.up_long"},
    {"Down (Long)", "settings.down_long"},
    {"Left (Long)", "settings.left_long"},
    {"Right (Long)", "settings.right_long"},
    {"Disable light control", "reader.disable_light_control"},
    {"Tap", "gesture.tap"},
    {"Double tap", "gesture.double_tap"},
    {"Swipe", "gesture.swipe"},
    {"Tap to set", "gesture.tap_to_set"},
    {"Tap to Set", "gesture.tap_to_set"},
    {"Tap zones", "gesture.tap_zones"},
    {"Tap Zones", "gesture.tap_zones"},
    {"Double tap zones", "gesture.double_tap_zones"},
    {"Double Tap zones", "gesture.double_tap_zones"},
    {"Swipe zones", "gesture.swipe_zones"},
    {"Swipe Up", "gesture.swipe_up"},
    {"Swipe Down", "gesture.swipe_down"},
    {"Swipe Left", "gesture.swipe_left"},
    {"Swipe Right", "gesture.swipe_right"},
    {"Swipe area", "gesture.swipe_area"},
    {"Swipe up area", "gesture.swipe_up_area"},
    {"Swipe down area", "gesture.swipe_down_area"},
    {"Swipe left area", "gesture.swipe_left_area"},
    {"Swipe right area", "gesture.swipe_right_area"},
    {"Tap area", "gesture.tap_area"},
    {"Double tap area", "gesture.double_tap_area"},
    {"Vertical Bookshelf", "widget.vertical_bookshelf"},
    {"Book Details", "widget.book_details"},
    {"Add image", "widget.add_image"},
    {"Save image on \"widgets\" folder.", "widget.save_image_widgets"},
    {"View details", "action.view_details"},
    {"View link", "action.view_link"},
    {"Home Button", "settings.home_button"},
    {"Home Double Tap", "settings.home_double_tap"},
    {"Turn off statistics", "settings.turn_off_statistics"},
    {"Centered", "value.centered"},
    {"Slide", "value.slide"},
    {"Slide Front", "value.slide_front"},
    {"Stack", "value.stack"},
    {"Panorama", "value.panorama"},
    {"Black", "value.black"},
    {"Gray", "value.gray"},
    {"Choose layout", "settings.choose_layout"},
    {"New theme +", "action.new_theme"},
    {"Create a new theme", "action.create_theme"},
    {"of your %u-minute goal", "widget.of_minute_goal"},
    {"Set a reading goal in Reader settings  >", "widget.set_reading_goal"},
    {"Please wait...", "wifi.please_wait"},
    {"Could not start server", "wifi.server_start_failed"},
    {"Press Back to try again", "wifi.try_again"},
    {"OPEN TRANSFER", "wifi.open_transfer_title"},
    {"Keep this screen open while transferring", "wifi.keep_open"},
    {"STEP 1", "wifi.step_one"},
    {"STEP 2", "wifi.step_two"},
    {"Join WiFi", "wifi.join_wifi"},
    {"Open Transfer", "wifi.open_transfer"},
    {"Could not start hotspot", "wifi.hotspot_start_failed"},
    {"Preparing USB transfer...", "usb.preparing"},
    {"Device connected", "usb.device_connected"},
    {"Transfer files from your computer", "usb.transfer_files_description"},
    {"Disconnecting device", "usb.disconnecting"},
    {"Could not start USB transfer", "usb.start_failed"},
    {"USB transfer connected", "usb.connected"},
    {"Instruction", "usb.instruction"},
    {"1. Connect cable to device.", "usb.instruction_connect_cable"},
    {"2. Connect the device to your PC.", "usb.instruction_connect_pc"},
    {"Transfer data", "usb.transfer_data"},
    {"Eject the drive before unplugging", "usb.eject_before_unplug"},
    {"Swipe up or press Back to cancel", "usb.swipe_cancel"},
    {"1. Download and install the CrossPoint Calibre plugin.", "wifi.calibre_install_instruction"},
    {"No saved Wi-Fi networks", "wifi.no_saved_networks"},
    {"Connecting to ", "wifi.connecting_to"},
    {"Unavailable", "wifi.unavailable"},
    {"Wifi", "network.wifi"},
    {"Manage saved WiFi networks", "wifi.manage_saved"},
    {"Add WiFi network", "wifi.add_network"},
    {"Set default", "wifi.set_default"},
    {"Select a WiFi network", "time.select_wifi"},
    {"Usb", "network.usb"},
    {"Bookmarks", "apps.bookmarks"},
    {"Highlights", "apps.highlights"},
    {"Favorites", "apps.favorites"},
    {"Statistics", "apps.statistics"},
    {"Dictionary", "apps.dictionary"},
    {"Store", "apps.store"},
    {"OPDS", "apps.opds"},
    {"Browse saved bookmarks", "apps.bookmarks_description"},
    {"Review highlighted passages", "apps.highlights_description"},
    {"Open your favorite books", "apps.favorites_description"},
    {"View reading progress and insights", "apps.statistics_description"},
    {"Look up saved words and definitions", "apps.dictionary_description"},
    {"Install fonts, languages, dictionaries, and plugins", "apps.store_description"},
    {"Browse books from OPDS catalogs", "apps.opds_description"},
    {"File Transfer", "device.file_transfer"},
    {"Bluetooth", "device.bluetooth"},
    {"Devices", "device.bluetooth_devices"},
    {"Scan", "device.bluetooth_scan"},
    {"Scan for remote", "device.bluetooth_scan_remote"},
    {"Map buttons", "device.bluetooth_map_buttons"},
    {"Enable", "action.enable"},
    {"No paired remotes", "device.bluetooth_no_paired"},
    {"Connecting...", "connection.connecting_state"},
    {"Scanning...", "connection.scanning"},
    {"Stop scan", "device.bluetooth_stop_scan"},
    {"Scan again", "device.bluetooth_scan_again"},
    {"Looking for HID remotes...", "device.bluetooth_looking"},
    {"No remotes found", "device.bluetooth_no_remotes"},
    {"BLE device", "device.bluetooth_device"},
    {"Status", "device.status"},
    {"Not set", "device.not_set"},
    {"Press remote button", "device.press_remote_button"},
    {"Wi-fi", "device.manage_via_wifi"},
    {"USB", "device.usb_file_transfer"},
    {"Calibre", "device.calibre_file_transfer"},
    {"Hotspot", "device.create_hotspot"},
    {"Manage books, settings, and files from your browser", "device.wifi_description"},
    {"Send books to the device from Calibre", "device.calibre_description"},
    {"Transfer books directly over USB", "device.usb_description"},
    {"Create a hotspot for wireless device management", "device.hotspot_description"},
    {"Wi-fi, Calibre, USB, and hotspot", "device.file_transfer_description"},
    {"Connect BLE remotes and map buttons", "device.bluetooth_description"},
    {"OPDS Browser", "device.opds_browser"},
    {"KOReader Sync", "device.koreader_sync"},
    {"Synchronize reading progress with KOReader", "device.koreader_sync_description"},
    {"Check for updates", "device.check_updates"},
    {"Check for firmware updates", "device.check_updates_description"},
    {"Choose dictionary", "device.choose_dictionary"},
    {"Device Information", "device.information"},
    {"View device and firmware information", "device.information_description"},
    {"Build Library", "library.build"},
    {"Transfer", "device.transfer"},
    {"Manage", "device.manage"},
    {"Wireless Connection", "device.wireless_connection"},
    {"Connect to PC", "device.connect_pc"},
    {"Create Hotspot", "device.create_hotspot"},
    {"Wifi Credentials", "device.wifi_credentials"},
    {"Bluetooth Devices", "device.bluetooth_devices"},
    {"Manage books, settings, and files from your browser", "device.wifi_description"},
    {"Transfer books directly over USB", "device.usb_description"},
    {"Wi-fi, Calibre, USB, and hotspot", "device.file_transfer_description"},
    {"Manage saved WiFi networks", "wifi.manage_saved"},
    {"Connect BLE remotes and map buttons", "device.bluetooth_description"},
    {"Shortcuts", "home.shortcuts"},
    {"Bookmarks", "home.bookmarks"},
    {"Highlights", "home.highlights"},
    {"Favorites", "home.favorites"},
    {"Dictionary", "home.dictionary"},
    {"Heatmap", "home.heatmap"},
    {"Favorite", "home.favorite"},
    {"Book", "home.book"},
    {"View Report", "home.view_report"},
    {"Remove favorite", "home.remove_favorite"},
    {"Remove Recent", "home.remove_recent"},
    {"Delete cache", "home.delete_cache"},
    {"No bookmarks yet", "home.no_bookmarks"},
    {"No highlights yet", "home.no_highlights"},
    {"No search results", "reader.no_search_results"},
    {"No favorites yet", "home.no_favorites"},
    {"No saved words yet", "home.no_saved_words"},
    {"Look up", "home.look_up"},
    {"Path", "metadata.path"},
    {"Series index", "metadata.series_index"},
    {"Publisher", "metadata.publisher"},
    {"Publication date", "metadata.publication_date"},
    {"Identifiers", "metadata.identifiers"},
    {"Title sort", "metadata.title_sort"},
    {"Author sort", "metadata.author_sort"},
    {"Calibre UUID", "metadata.calibre_uuid"},
    {"Calibre timestamp", "metadata.calibre_timestamp"},
    {"Description, dates, UUID + custom fields", "metadata.description_fields"},
    {"Transcribe note", "home.transcribe_note"},
    {"Preview unavailable", "home.preview_unavailable"},
    {"Untitled book", "home.untitled_book"},
    {"Nothing to look up.", "home.nothing_to_look_up"},
    {"No dictionary selected. Pick one in Settings > Reader > Choose dictionary.", "home.no_dictionary_selected"},
    {"Go to 'Apps' > 'Dictionary' to set the dictionary.", "home.no_dictionary_instruction"},
    {"Could not open the selected dictionary.", "home.dictionary_open_failed"},
    {"No definition found.", "home.no_definition"},
    {"Looking up...", "home.looking_up"},
    {"Saved", "home.saved"},
    {"Next", "action.next"},
    {"Note", "home.note"},
    {"Folders", "library.folders"},
    {"All books", "library.all_books"},
    {"Reading", "library.reading"},
    {"Finished", "library.finished"},
    {"Author", "library.author"},
    {"Authors", "library.authors"},
    {"Tags", "library.tags"},
    {"Series", "library.series"},
    {"Title", "library.title"},
    {"Folder", "library.folder"},
    {"A-Z", "library.az"},
    {"Z-A", "library.za"},
    {"EPUB", "library.epub"},
    {"PDF", "library.pdf"},
    {"TXT", "library.txt"},
    {"XTC", "library.xtc"},
    {"All", "library.all"},
    {"Type", "library.type"},
    {"Options", "library.options"},
    {"Hide finished books", "library.hide_finished"},
    {"Yes", "action.yes"},
    {"No", "action.no"},
    {"Clear", "action.clear"},
    {"Disconnect", "action.disconnect"},
    {"Sort", "library.sort"},
    {"Filter", "library.filter"},
    {"Mark as favorite", "library.mark_favorite"},
    {"Mark as completed", "library.mark_completed"},
    {"Delete Book", "library.delete_book"},
    {"Favorites", "library.favorites"},
    {"No items in this plugin view", "library.no_plugin_items"},
    {"Generate Metadata in Settings first", "library.generate_metadata_first"},
    {"Generate metadata", "library.generate_metadata"},
    {"in settings first", "library.in_settings_first"},
    {"No books in this folder", "library.no_books_in_folder"},
    {"Build the library index first", "library.build_index_first"},
    {"Root", "library.root"},
    {"No matching books", "search.no_matching_books"},
    {"View description", "home.view_description"},
    {"Tap a heatmap day", "heatmap.tap_day"},
    {"No books recorded", "heatmap.no_books_recorded"},
    {"Books read", "statistics.books_read"},
    {"of your books", "statistics.of_your_books"},
    {"are finished.", "statistics.are_finished"},
    {"Books finished", "statistics.books_finished"},
    {"Books opened", "statistics.books_opened"},
    {"%uh %um", "statistics.duration_hours_minutes"},
    {"%uh", "statistics.duration_hours"},
    {"%um", "statistics.duration_minutes"},
    {"Avg · %um/day", "statistics.average_minutes_per_day"},
    {"Avg · %um/month", "statistics.average_minutes_per_month"},
    {"No recent book", "statistics.no_recent_book"},
    {"Book progress: %.0f%%", "statistics.book_progress"},
    {"Average / Session", "statistics.average_session"},
    {"Next page", "action.next_page"},
    {"Previous page", "action.previous_page"},
    {"Exit", "action.exit"},
    {"Reset", "action.reset"},
    {"OK", "action.ok"},
    {"Install", "action.install"},
    {"Disable", "action.disable"},
    {"WiFi Networks", "wifi.networks"},
    {"Enter WiFi Password", "wifi.enter_password"},
    {"Searching for connections", "wifi.searching"},
    {"No networks found", "wifi.no_networks"},
    {"Press Connect to scan again", "wifi.scan_again"},
    {"(Locked)", "wifi.locked"},
    {"Connect", "action.connect"},
    {"Connecting to", "wifi.connecting"},
    {"Please wait...", "wifi.please_wait"},
    {"Network:", "wifi.network"},
    {"Continue", "action.continue"},
    {"Forget network and remove saved password?", "wifi.forget_prompt"},
    {"Forget network", "wifi.forget"},
    {"[Cancel]", "wifi.cancel_selected"},
    {"[Forget network]", "wifi.forget_selected"},
    {"Error: General failure", "wifi.error_general"},
    {"Error: Network not found", "wifi.error_network_not_found"},
    {"Error: Connection timeout", "wifi.error_timeout"},
    {"MAC address: %02x-%02x-%02x-%02x-%02x-%02x", "wifi.mac_address"},
    {"%zu networks found", "wifi.networks_found"},
    {"Hotspot", "wifi.hotspot"},
    {"Could not start hotspot", "wifi.hotspot_start_failed"},
    {"Press Back to try again", "wifi.try_again"},
    {"STEP 1", "wifi.step_one"},
    {"Join WiFi", "wifi.join_wifi"},
    {"STEP 2", "wifi.step_two"},
    {"Open Transfer", "wifi.open_transfer"},
    {"Local Network", "wifi.local_network"},
    {"Could not start server", "wifi.server_start_failed"},
    {"OPEN TRANSFER", "wifi.open_transfer_title"},
    {"Keep this screen open while transferring", "wifi.keep_open"},
    {"Press Back to return", "wifi.press_back_return"},
    {"CALIBRE", "wifi.calibre"},
    {"Download and install", "wifi.download_and_install"},
    {"CrossPoint Calibre", "wifi.crosspoint_calibre"},
    {"plugin", "wifi.plugin"},
    {"Choose Send to device in Calibre", "wifi.calibre_instruction"},
    {"OPDS Server", "opds.server"},
    {"Add OPDS server", "opds.add_server"},
    {"OPDS Server Name", "opds.server_name"},
    {"OPDS Server URL", "opds.server_url"},
    {"OPDS Username", "opds.username"},
    {"OPDS Password", "opds.password"},
    {"Checking WiFi...", "opds.checking_wifi"},
    {"Loading...", "opds.loading"},
    {"Error:", "opds.error"},
    {"Downloading...", "opds.downloading"},
    {"No entries found", "opds.no_entries"},
    {"No server URL configured", "opds.no_server_url"},
    {"Failed to fetch feed", "opds.fetch_failed"},
    {"Failed to parse feed", "opds.parse_failed"},
    {"Download failed", "opds.download_failed"},
    {"WiFi connection failed", "opds.wifi_failed"},
    {"Menu", "action.menu"},
    {"KOReader", "koreader.title"},
    {"Username", "koreader.username"},
    {"Password", "koreader.password"},
    {"Sync Server URL", "koreader.server_url"},
    {"Matching", "koreader.document_matching"},
    {"Sign Up", "koreader.sign_up"},
    {"Authenticate", "koreader.authenticate"},
    {"Not Set", "koreader.not_set"},
    {"Set", "koreader.set"},
    {"Filename", "koreader.filename"},
    {"Binary", "koreader.binary"},
    {"No credentials", "koreader.credentials_required"},
    {"KOReader Username", "koreader.username_prompt"},
    {"KOReader Password", "koreader.password_prompt"},
    {"KOReader Sign Up", "koreader.sign_up_title"},
    {"KOReader Auth", "koreader.auth_title"},
    {"Creating account...", "koreader.creating_account"},
    {"Authenticating...", "koreader.authenticating"},
    {"Account created!", "koreader.account_created"},
    {"Successfully authenticated!", "koreader.authenticated"},
    {"Username is already registered", "koreader.username_exists"},
    {"Success!", "koreader.success"},
    {"KOReader sync is ready to use", "koreader.ready"},
    {"Sign-up failed", "koreader.sign_up_failed"},
    {"Authentication Failed", "koreader.auth_failed"},
    {"Authentication failed", "koreader.authentication_failed"},
    {"Server error (try again later)", "koreader.server_error"},
    {"JSON parse error", "koreader.json_error"},
    {"No progress found (first time reading this book?)", "koreader.no_progress_found"},
    {"Unknown error", "koreader.unknown_error"},
    {"Done", "action.done"},
    {"Update", "ota.update"},
    {"INSTALLING UPDATE", "ota.installing_title"},
    {"Installing firmware", "ota.installing_firmware"},
    {"Please keep the device powered on.", "ota.keep_powered"},
    {"Preparing package", "ota.preparing"},
    {"Online update", "ota.online"},
    {"SD card firmware", "ota.sd_firmware"},
    {"Check for a newer firmware version online", "ota.online_description"},
    {"Install firmware from an SD card", "ota.sd_firmware_description"},
    {"Choose a network above.", "ota.choose_network"},
    {"This may take a moment.", "ota.wait"},
    {"Firmware package", "ota.package"},
    {"CURRENT VERSION", "ota.current_version"},
    {"AVAILABLE UPDATE", "ota.available_update"},
    {"PACKAGE", "ota.package_label"},
    {"No firmware .bin files found.", "ota.no_files"},
    {"Put .bin files in / or /firmware.", "ota.put_files"},
    {"SD FIRMWARE", "ota.sd_firmware_title"},
    {"Install update?", "ota.install_question"},
    {"Keep the device powered on during install.", "ota.keep_powered_install"},
    {"Firmware file is missing.", "ota.file_missing"},
    {"No update available", "ota.no_update"},
    {"Update failed", "ota.failed"},
    {"Update complete", "ota.complete"},
    {"Press and hold power button to turn back on", "ota.power_cycle"},
    {"Choose dictionary", "dictionary.choose"},
    {"Select dictionary", "dictionary.select"},
    {"No dictionaries found.", "dictionary.none"},
    {"Put StarDict folders under /dictionaries/", "dictionary.install_hint"},
    {"FIRMWARE", "device_info.firmware"},
    {"BOARD", "device_info.board"},
    {"DISPLAY", "device_info.display"},
    {"CHIP", "device_info.chip"},
    {"FLASH", "device_info.flash"},
    {"PSRAM", "device_info.psram"},
    {"FREE HEAP", "device_info.free_heap"},
    {"ESP-IDF", "device_info.esp_idf"},
    {"MAC ADDRESS", "device_info.mac_address"},
    {"Unknown", "device_info.unknown"},
    {"Select timezone", "time.select_timezone"},
    {"Sync time", "time.sync"},
    {"Search timezone", "time.search_timezone"},
    {"No matching timezones", "time.no_matching_timezones"},
    {"Select network", "time.select_network"},
    {"Loading timezones", "time.loading_timezones"},
    {"Time synced", "time.synced"},
    {"Time sync failed", "time.sync_failed"},
    {"Select a WiFi network", "time.select_wifi"},
    {"WiFi was not connected", "time.wifi_not_connected"},
    {"Downloading complete timezone list", "time.downloading_timezones"},
    {"Could not load timezones", "time.load_failed"},
    {"Automatic (network)", "time.automatic_network"},
    {"Applying timezone", "time.applying_timezone"},
    {"Could not apply timezone", "time.apply_failed"},
    {"Syncing from pool.ntp.org", "time.syncing"},
    {"NTP did not return time", "time.ntp_failed"},
    {"%02u:%02u saved to RTC", "time.saved_to_rtc"},
    {"%02u:%02u synced", "time.synced_at"},
    {"Loading languages...", "language.loading"},
    {"Please wait", "language.please_wait"},
    {"Tap a language to download it.", "language.tap_to_download"},
    {"No language packages found.", "language.no_packages"},
    {"Could not load language packages.", "language.load_failed"},
    {"Downloading and installing...", "language.downloading"},
    {"Could not start download.", "language.download_start_failed"},
    {"DOWNLOADING LANGUAGE", "language.downloading_title"},
    {"Installing language package", "language.installing"},
    {"Language installed.", "language.installed"},
    {"Language selected.", "language.selected"},
    {"Could not select language.", "language.select_failed"},
    {"Language removed.", "language.removed"},
    {"Language removal failed.", "language.remove_failed"},
    {"Language installation failed.", "language.install_failed"},
    {"Wi-Fi connection failed. Tap Retry.", "language.wifi_failed"},
    {"Store", "menu.store"},
    {"Plugin", "menu.plugin_manager"},
    {"Font", "store.font"},
    {"Browse and install reading fonts", "store.font_description"},
    {"Add translations and system languages", "store.language_description"},
    {"Dictionary", "store.dictionary"},
    {"Browse and install dictionaries", "store.dictionary_description"},
    {"Plugins", "store.plugins"},
    {"Explore optional reading extensions", "store.plugins_description"},
    {"Coming soon...", "store.coming_soon"},
    {"Anki Export", "plugin.study_cards.name"},
    {"Adds anki supported export", "plugin.study_cards.description"},
    {"Add to study", "plugin.study_cards.add"},
    {"Tap a plugin to install it.", "plugin.tap_to_install"},
    {"No plugins available.", "plugin.no_plugins"},
    {"Plugin disabled. Card data was kept.", "plugin.disabled"},
    {"Plugin removal failed.", "plugin.remove_failed"},
    {"Plugin installed.", "plugin.installed"},
    {"Plugin installation failed.", "plugin.install_failed"},
    {"Could not start download.", "plugin.download_start_failed"},
    {"Downloading and installing...", "plugin.downloading"},
    {"Anki Export", "plugin.study_cards.web.title"},
    {"Loading...", "plugin.study_cards.web.loading_summary"},
    {"Download JSON", "plugin.study_cards.web.download_json"},
    {"Download for Anki", "plugin.study_cards.web.download_anki"},
    {"Loading cards...", "plugin.study_cards.web.loading"},
    {"Front", "plugin.study_cards.web.front"},
    {"Back / answer", "plugin.study_cards.web.back"},
    {"Write the answer shown on the back of this card", "plugin.study_cards.web.answer_placeholder"},
    {"Save answer", "plugin.study_cards.web.save_answer"},
    {"Saved", "plugin.study_cards.web.saved"},
    {"No study cards yet. Select text in a book and choose “Add to study”.", "plugin.study_cards.web.empty"},
    {"Unavailable", "plugin.study_cards.web.unavailable"},
    {"Could not load cards", "plugin.study_cards.web.load_failed"},
    {"Could not save answer", "plugin.study_cards.web.save_failed"},
    {"Could not export cards", "plugin.study_cards.web.export_failed"},
    {"Open", "action.open"},
    {"Page -", "action.page_previous"},
    {"Page +", "action.page_next"},
    {"\xC2\xAB Back", "action.back"},
    {"Display ", "settings.display"},
    {"Device ", "settings.device"},
    {"Hide Battery %", "settings.hide_battery"},
    {"Keyboard", "settings.keyboard"},
    {"Text size", "settings.text_size"},
    {"Thumbnail size", "settings.thumbnail_size"},
    {"Face", "settings.clock_face"},
    {"Format", "settings.clock_format"},
    {"Hide", "settings.clock_hide"},
    {"Cover Mode", "settings.cover_mode"},
    {"Thumbnail corners", "settings.thumbnail_corners"},
    {"Flick page turn", "settings.flick_page_turn"},
    {"Flick sensitivity", "settings.flick_sensitivity"},
    {"Power Button", "settings.short_power_button"},
    {"Haptic feedback", "settings.haptic_feedback"},
    {"Dark", "value.dark"},
    {"Light", "value.light"},
    {"Custom", "value.custom"},
    {"Recent Book", "value.recent_book"},
    {"Transparent", "value.transparent_cover"},
    {"Date Time", "value.date_time"},
    {"Widget", "value.widget"},
    {"Never", "value.never"},
    {"In Reader", "value.in_reader"},
    {"Always", "value.always"},
    {"Small", "value.small"},
    {"Medium", "value.medium"},
    {"Large", "value.large"},
    {"Actual", "value.actual"},
    {"Even", "value.even"},
    {"12 hour", "value.12_hour"},
    {"24 hour", "value.24_hour"},
    {"Fill", "value.fill"},
    {"Crop", "value.crop"},
    {"Contrast", "value.contrast"},
    {"Inverted", "value.inverted"},
    {"Low", "value.low"},
    {"High", "value.high"},
    {"Square", "value.square"},
    {"Rounded", "value.rounded"},
    {"Subtle", "value.subtle"},
    {"1 min", "value.1_min"},
    {"5 min", "value.5_min"},
    {"10 min", "value.10_min"},
    {"15 min", "value.15_min"},
    {"30 min", "value.30_min"},
    {"Home Page", "value.home_page"},
    {"Normal", "value.normal"},
    {"Sleep", "value.sleep"},
    {"Refresh", "value.refresh"},
    {"Button & Gestures", "menu.button_gestures"},
    {"Font Family", "menu.font_family"},
    {"Text Anti-Aliasing", "menu.text_antialiasing"},
    {"Time to Sleep", "menu.time_to_sleep"},
    {"Power off mode", "menu.power_off_mode"},
    {"Boot Mode", "menu.boot_mode"},
    {"Deep sleep", "value.deep_sleep"},
    {"Quick Wake", "value.quick_wake"},
    {"Theme", "menu.theme"},
    {"Themes", "theme.themes"},
    {"Customize", "theme.customize"},
    {"Current theme", "theme.current"},
    {"Home screen theme", "theme.home_description"},
    {"Sleep screen theme", "theme.sleep_description"},
    {"Tap to edit settings", "theme.tap_to_edit_settings"},
    {"Display", "menu.display"},
    {"Clock", "menu.clock"},
    {"Image", "menu.image"},
    {"Actions", "menu.actions"},
    {"Quick Actions", "menu.quick_actions"},
    {"Refresh Frequency", "menu.refresh_frequency"},
    {"Auto Turn", "menu.page_auto_turn"},
    {"Image Quality", "menu.image_quality"},
    {"Daily Reading Goal", "menu.daily_reading_goal"},
    {"Hyphenation", "menu.hyphenation"},
    {"Preset", "menu.preset"},
    {"No actions available.", "action.no_actions"},
    {"Start Sync", "action.start_sync"},
    {"Name this preset", "preset.name_prompt"},
    {"Rename preset", "preset.rename_prompt"},
    {"Save new preset?", "preset.save_new"},
    {"Calibrate screen", "action.calibrate_screen"},
    {"Clear display buffers and reset the panel", "action.calibrate_screen_description"},
    {"Delete Cache", "action.delete_cache"},
    {"Generate Metadata", "action.generate_metadata"},
    {"Remove generated cache files", "action.delete_cache_description"},
    {"Build metadata for your books", "action.generate_metadata_description"},
    {"Generate", "action.generate"},
    {"Preparing...", "metadata.preparing"},
    {"Processed %d of %d books", "metadata.processed_of"},
    {"Processed %d books", "metadata.processed"},
    {"Completed %d books, %d failed", "metadata.completed"},
    {"Stop", "metadata.stop"},
    {"Thumbnails: %d new, %d existing, %d failed", "metadata.thumbnail_summary"},
    {"New preset +", "action.new_preset"},
    {"Create a new reader preset", "preset.create_description"},
    {"Save", "action.save"},
    {"Discard", "action.discard"},
    {"Cancel", "action.cancel"},
    {"Edit", "action.edit"},
    {"Rename", "action.rename"},
    {"Delete", "action.delete"},
    {"Default", "action.default"},
    {"Retry", "action.retry"},
    {"Download", "action.download"},
    {"Upload", "action.upload"},
    {"Back", "action.back"},
    {"Dir Up", "action.dir_up"},
    {"Dir Down", "action.dir_down"},
    {"Prev", "action.previous"},
    {"Up", "action.up"},
    {"Down", "action.down"},
    {"SPACE", "keyboard.space"},
    {"DEL", "keyboard.delete"},
    {"CAPS", "keyboard.caps"},
    {"SHIFT", "keyboard.shift"},
    {"NUM", "keyboard.num"},
    {"SYMBOL", "keyboard.symbol"},
    {"Select", "action.select"},
    {"Toggle", "action.toggle"},
    {"Network error", "network.error"},
    {"Button", "settings.button"},
    {"Gestures", "settings.gestures"},
    {"Set up quick actions menu", "settings.quick_actions_setup"},
    {"Disable light control", "settings.disable_light_control"},
    {"Swipe", "value.swipe"},
    {"Tap", "value.tap"},
    {"Table of Content", "reader_action.table_of_content"},
    {"Left", "button.left"},
    {"Right", "button.right"},
    {"Up (Short)", "button.up_short"},
    {"Up (Long)", "button.up_long"},
    {"Down (Short)", "button.down_short"},
    {"Down (Long)", "button.down_long"},
    {"Left (Short)", "button.left_short"},
    {"Left (Long)", "button.left_long"},
    {"Right (Short)", "button.right_short"},
    {"Right (Long)", "button.right_long"},
    {"Power", "button.power"},
    {"Style", "reader_setting.style"},
    {"Size", "reader_setting.size"},
    {"Alignment", "reader_setting.alignment"},
    {"Extra Small", "value.extra_small"},
    {"X Large", "value.x_large"},
    {"Justify", "value.justify"},
    {"Center", "value.center"},
    {"Book's style", "value.book_style"},
    {"Portrait", "value.portrait"},
    {"Landscape CW", "value.landscape_cw"},
    {"Landscape CCW", "value.landscape_ccw"},
    {"Line height", "reader_setting.line_height"},
    {"Word spacing", "reader_setting.word_spacing"},
    {"Extra Paragraph Spacing", "reader_setting.extra_paragraph_spacing"},
    {"Indent", "reader_setting.indent"},
    {"Margins", "reader_setting.margins"},
    {"Syncing time...", "sync.syncing_time"},
    {"Calculating document hash...", "sync.calculating_document_hash"},
    {"Fetching remote progress...", "sync.fetching_remote_progress"},
    {"Uploading progress...", "sync.uploading_progress"},
    {"Syncing highlights and statistics...", "sync.syncing_highlights_statistics"},
    {"Failed to calculate document hash", "sync.document_hash_failed"},
    {"Remote Progress", "sync.remote_progress"},
    {"Current Progress", "sync.current_progress"},
    {"Page %d", "sync.page"},
    {"Page %d/%d", "sync.page_of"},
    {"%.2f%% overall", "sync.percent_overall"},
    {"Peak", "statistics.peak"},
    {"Orientation", "reader_setting.orientation"},
    {"Bionic Reading", "reader_setting.bionic_reading"},
    {"Dark mode", "reader_setting.dark_mode"},
    {"Guide Lines", "reader_setting.guide_lines"},
    {"Grid", "value.grid"},
    {"Notebook", "value.notebook"},
    {"Left", "reader_setting.left_section"},
    {"Middle", "reader_setting.middle_section"},
    {"Right", "reader_setting.right_section"},
    {"Full Bar", "reader_setting.full_bar"},
    {"Page Numbers", "status.page_numbers"},
    {"Percentage", "status.percentage"},
    {"Chapter Title", "status.chapter_title"},
    {"Battery Icon", "status.battery_icon"},
    {"Battery %", "status.battery_percentage"},
    {"Battery Icon+%", "status.battery_icon_percentage"},
    {"Progress Bar", "status.progress_bar"},
    {"Progress Bar+%", "status.progress_bar_percentage"},
    {"Page Bars", "status.page_bars"},
    {"Book Title", "status.book_title"},
    {"Author Name", "status.author_name"},
    {"Page Num+%", "status.page_numbers_percentage"},
    {"Time Left (Chapter)", "status.time_left_chapter"},
    {"Time Left (Book)", "status.time_left_book"},
    {"The quick brown fox jumps over the lazy dog while the printing press hums softly.", "preview.paragraph_one"},
    {"Good typography is invisible.", "preview.paragraph_two"},
    {"Chapter Three", "preview.chapter_three"},
    {"The Example Book", "preview.example_book"},
    {"Jane Author", "preview.jane_author"},
    {"First list item here", "preview.first_list_item"},
    {"Second list item too", "preview.second_list_item"},
    {"None", "reader_action.none"},
    {"Page Next", "reader_action.page_next"},
    {"Page Previous", "reader_action.page_previous"},
    {"Open Settings", "reader_action.open_settings"},
    {"Annotate", "reader_action.annotate"},
    {"Dictionary", "reader_action.dictionary"},
    {"Page Refresh", "reader_action.page_refresh"},
    {"Previous Chapter", "reader_action.chapter_skip_next"},
    {"Next Chapter", "reader_action.chapter_skip_previous"},
    {"Bookmark", "reader_action.bookmark"},
    {"Table of Contents", "reader_action.table_of_contents"},
    {"Change Orientation", "reader_action.change_orientation"},
    {"Apply Preset", "reader_action.apply_preset"},
    {"Generate Full Data", "reader_action.generate_full_data"},
    {"Generate Thumbnail", "reader_action.generate_thumbnail"},
    {"Go to Percent", "reader_action.go_to_percent"},
    {"Toggle Light", "reader_action.toggle_light"},
    {"Light On/Off", "settings.light_on_off"},
    {"Off", "value.off"},
    {"1 page", "value.1_page"},
    {"5 pages", "value.5_pages"},
    {"10 pages", "value.10_pages"},
    {"15 pages", "value.15_pages"},
    {"30 pages", "value.30_pages"},
    {"10 sec", "value.10_sec"},
    {"20 sec", "value.20_sec"},
    {"30 sec", "value.30_sec"},
    {"40 sec", "value.40_sec"},
    {"50 sec", "value.50_sec"},
    {"60 sec", "value.60_sec"},
    {"70 sec", "value.70_sec"},
    {"80 sec", "value.80_sec"},
    {"90 sec", "value.90_sec"},
    {"100 sec", "value.100_sec"},
    {"110 sec", "value.110_sec"},
    {"120 sec", "value.120_sec"},
    {"130 sec", "value.130_sec"},
    {"140 sec", "value.140_sec"},
    {"150 sec", "value.150_sec"},
    {"160 sec", "value.160_sec"},
    {"170 sec", "value.170_sec"},
    {"180 sec", "value.180_sec"},
    {"35 min", "value.35_min"},
    {"40 min", "value.40_min"},
    {"45 min", "value.45_min"},
    {"50 min", "value.50_min"},
    {"55 min", "value.55_min"},
    {"60 min", "value.60_min"},
    {"65 min", "value.65_min"},
    {"70 min", "value.70_min"},
    {"75 min", "value.75_min"},
    {"80 min", "value.80_min"},
    {"85 min", "value.85_min"},
    {"90 min", "value.90_min"},
    {"95 min", "value.95_min"},
    {"100 min", "value.100_min"},
    {"105 min", "value.105_min"},
    {"110 min", "value.110_min"},
    {"115 min", "value.115_min"},
    {"120 min", "value.120_min"},
    {"ON", "value.on"},
    {"OFF", "value.off"},
    {"On", "value.on"},
    {"Add note", "reader.annotation_add_note"},
    {"Page note", "reader.page_note"},
    {"Authors ready", "metadata.authors_ready"},
    {"Average / Page", "statistics.average_page"},
    {"Book title", "widget.book_title"},
    {"Brightness", "display.brightness"},
    {"Build author metadata for the library", "metadata.author_build_description"},
    {"Cache cleared", "cache.cleared"},
    {"Calendar unavailable", "calendar.unavailable"},
    {"Chapters", "statistics.chapters"},
    {"Check serial output for details", "cache.serial_details"},
    {"Choose an image", "image.choose"},
    {"Choose image", "image.choose_image"},
    {"Clear failed", "cache.clear_failed"},
    {"Clearing...", "cache.clearing"},
    {"Connect to the following:", "wifi.connect_to"},
    {"Connected", "connection.connected"},
    {"Cool", "display.cool"},
    {"Crop to fill", "image.crop_to_fill"},
    {"Day streak", "statistics.day_streak"},
    {"Empty book", "reader.empty_book"},
    {"Empty file", "reader.empty_file"},
    {"End of book", "reader.end_of_book"},
    {"Existing metadata is replaced.", "metadata.replace_notice"},
    {"Failed", "status.failed"},
    {"Font download", "font.download"},
    {"Full height", "widget.full_height"},
    {"GENERATE AUTHORS", "metadata.generate_authors"},
    {"GENERATING AUTHORS", "metadata.generating_authors"},
    {"Generation failed", "metadata.generation_failed"},
    {"Generation stopped", "metadata.generation_stopped"},
    {"Goal", "statistics.goal"},
    {"Heatmap unavailable", "statistics.heatmap_unavailable"},
    {"Highlight", "reader.highlight"},
    {"Remove highlight", "reader.remove_highlight"},
    {"Remove Highlight", "reader.remove_highlight"},
    {"Disable highlight", "reader.disable_highlight"},
    {"Disable Highlight", "reader.disable_highlight"},
    {"Disable swipe highlight", "reader.disable_swipe_highlight"},
    {"Disable Swipe Highlight", "reader.disable_swipe_highlight"},
    {"Buttons", "settings.buttons"},
    {"Humidity", "weather.humidity"},
    {"Image unavailable", "image.unavailable"},
    {"Installed — tap to remove", "dictionary.installed_tap_remove"},
    {"Installing", "status.installing"},
    {"Instruction", "network.instruction"},
    {"Instructions", "network.instructions"},
    {"KOREADER", "koreader.title_upper"},
    {"Label color", "widget.label_color"},
    {"Less", "statistics.less"},
    {"Loading library...", "library.loading"},
    {"Memory error", "reader.memory_error"},
    {"More", "statistics.more"},
    {"No chapters", "reader.no_chapters"},
    {"No credentials configured", "koreader.no_credentials_configured"},
    {"No favorites", "home.no_favorites_empty"},
    {"No recent", "home.no_recent"},
    {"No recent books", "home.no_recent_books"},
    {"No remote progress found", "koreader.no_remote_progress"},
    {"No table of contents", "reader.no_table_of_contents"},
    {"Not connected", "connection.not_connected"},
    {"Opening book...", "reader.opening_book"},
    {"Padding", "image.padding"},
    {"Page load error", "reader.page_load_error"},
    {"Pages", "statistics.pages"},
    {"Position", "image.position"},
    {"Progress uploaded!", "koreader.progress_uploaded"},
    {"Random", "image.random"},
    {"Reading heatmap", "statistics.reading_heatmap"},
    {"Reading Sessions", "statistics.reading_sessions"},
    {"Reading Time", "statistics.reading_time"},
    {"Ready", "status.ready"},
    {"Ready to sync this book", "koreader.ready_to_sync"},
    {"Refresh library index to load books", "statistics.refresh_library_index"},
    {"Scan and connect", "wifi.scan_connect"},
    {"Scanning library", "metadata.scanning_library"},
    {"Select a cache group", "cache.select_group"},
    {"Select Chapter", "reader.select_chapter"},
    {"Sensor not found", "weather.sensor_not_found"},
    {"Set up KOReader account in Settings", "koreader.setup_account"},
    {"Shadow style", "widget.shadow_style"},
    {"Show author", "widget.show_author"},
    {"Show progress", "widget.show_progress"},
    {"Show rating", "widget.show_rating"},
    {"Show title", "widget.show_title"},
    {"Statistics unavailable", "statistics.unavailable"},
    {"Stopped", "status.stopped"},
    {"Summary", "statistics.summary"},
    {"Bar Chart", "statistics.bar_chart"},
    {"Line Chart", "statistics.line_chart"},
    {"Daily Reading", "statistics.daily_reading"},
    {"Reading Trend", "statistics.reading_trend"},
    {"Weekly Goals", "statistics.weekly_goals"},
    {"Top Books", "statistics.top_books"},
    {"Current daily goal", "statistics.current_daily_goal"},
    {"Set a daily reading goal", "statistics.set_daily_goal"},
    {"Last 28 days", "statistics.last_28_days"},
    {"Last 14 days", "statistics.last_14_days"},
    {"Last 7 days", "statistics.last_7_days"},
    {"vs previous period", "statistics.previous_period"},
    {"Book %u", "statistics.book_number"},
    {"No book reading recorded", "statistics.no_book_reading"},
    {"More space needed", "statistics.more_space"},
    {"%+.0f%%", "statistics.period_change_format"},
    {"%02u/%02u", "statistics.date_format"},
    {"%d%%", "statistics.goal_percentage_format"},
    {"Sync failed", "koreader.sync_failed"},
    {"Tap Back to return", "action.tap_back_return"},
    {"Tap to go back", "action.tap_to_go_back"},
    {"Temperature", "weather.temperature"},
    {"This month", "statistics.this_month"},
    {"This week", "statistics.this_week"},
    {"This year", "statistics.this_year"},
    {"Today's Reading", "statistics.todays_reading"},
    {"Today's Reading unavailable", "statistics.todays_reading_unavailable"},
    {"Today's Stat", "widget.todays_stat"},
    {"TODAY'S TIME", "statistics.todays_time"},
    {"PAGES READ", "statistics.pages_read"},
    {"Hours", "statistics.hours"},
    {"pages", "statistics.pages_lower"},
    {"Styles", "settings.styles"},
    {"Activity", "widget.style_activity"},
    {"Goal summary", "widget.style_goal_summary"},
    {"Total Hours", "statistics.total_hours"},
    {"Transfer data", "network.transfer_data"},
    {"Unit", "weather.unit"},
    {"Upload current position?", "reader.upload_current_position"},
    {"View", "statistics.view"},
    {"Waiting", "status.waiting"},
    {"Calendar", "calendar.title"},
    {"Stats", "statistics.short_title"},
    {"Books", "statistics.books_label"},
    {"Daily", "heatmap.daily"},
    {"Weekly", "heatmap.weekly"},
    {"Monthly", "heatmap.monthly"},
    {"Mon", "calendar.mon"},
    {"Tue", "calendar.tue"},
    {"Wed", "calendar.wed"},
    {"Thu", "calendar.thu"},
    {"Fri", "calendar.fri"},
    {"Sat", "calendar.sat"},
    {"Sun", "calendar.sun"},
    {"Jan", "calendar.jan"},
    {"Feb", "calendar.feb"},
    {"Mar", "calendar.mar"},
    {"Apr", "calendar.apr"},
    {"May", "calendar.may"},
    {"Jun", "calendar.jun"},
    {"Jul", "calendar.jul"},
    {"Aug", "calendar.aug"},
    {"Sep", "calendar.sep"},
    {"Oct", "calendar.oct"},
    {"Nov", "calendar.nov"},
    {"Dec", "calendar.dec"},
    {"January", "calendar.january"},
    {"February", "calendar.february"},
    {"March", "calendar.march"},
    {"April", "calendar.april"},
    {"June", "calendar.june"},
    {"July", "calendar.july"},
    {"August", "calendar.august"},
    {"September", "calendar.september"},
    {"October", "calendar.october"},
    {"November", "calendar.november"},
    {"December", "calendar.december"},
    {"Border", "theme.border"},
    {"Bottom", "reader_setting.bottom"},
    {"Compact", "value.compact"},
    {"Cover mode", "settings.cover_mode"},
    {"Library index", "cache.library_index"},
    {"List", "library.list"},
    {"Rating", "library.rating"},
    {"Quality", "image.quality"},
    {"Sans Serif", "font.sans_serif"},
    {"Section size", "theme.section_size"},
    {"Serif", "font.serif"},
    {"Sessions", "statistics.sessions"},
    {"Thumbnail list", "library.thumbnail_list"},
    {"Thumbnails", "library.thumbnails"},
    {"Thumbnails 3x2", "library.thumbnails_3x2"},
    {"Top", "reader_setting.top"},
    {"Warm", "display.warm"},
};

std::string trim(const std::string& input) {
  size_t first = 0;
  while (first < input.size() && std::isspace(static_cast<unsigned char>(input[first]))) ++first;
  size_t last = input.size();
  while (last > first && std::isspace(static_cast<unsigned char>(input[last - 1]))) --last;
  return input.substr(first, last - first);
}

bool parseScalar(const std::string& source, std::string& output) {
  const std::string value = trim(source);
  if (value.empty()) {
    output.clear();
    return true;
  }
  if (value.front() != '"') {
    output = value;
    return true;
  }

  output.clear();
  bool escaped = false;
  for (size_t i = 1; i < value.size(); ++i) {
    const char c = value[i];
    if (escaped) {
      switch (c) {
        case 'n':
          output.push_back('\n');
          break;
        case 'r':
          output.push_back('\r');
          break;
        case 't':
          output.push_back('\t');
          break;
        default:
          output.push_back(c);
          break;
      }
      escaped = false;
    } else if (c == '\\') {
      escaped = true;
    } else if (c == '"') {
      return true;
    } else {
      output.push_back(c);
    }
  }
  return false;
}

bool parseTranslationLine(const std::string& line, std::string& key, std::string& value) {
  const std::string content = trim(line);
  if (content.empty() || content.front() == '#') return false;
  const size_t colon = content.find(':');
  if (colon == std::string::npos) return false;
  if (!parseScalar(content.substr(0, colon), key) || key.empty()) return false;
  return parseScalar(content.substr(colon + 1), value);
}

bool loadLanguageFile(const std::string& code, TranslationVector& loaded, std::string& name) {
  if (!SdMan.ready() || code.empty()) return false;

  const std::string path = "/.system/lang/" + code + "/translate.yml";
  SdIoMutex::Lock ioLock;
  FsFile file = SdMan.open(path.c_str(), O_READ);
  if (!file) return false;

  loaded.clear();
  name.clear();
  bool inTranslations = false;
  std::string line;
  char buffer[512];
  while (file.available()) {
    const int read = file.read();
    if (read < 0) break;
    const char c = static_cast<char>(read);
    if (c == '\r') continue;
    if (c != '\n') {
      if (line.size() < sizeof(buffer) - 1) line.push_back(c);
      continue;
    }

    const std::string content = trim(line);
    if (content == "translations:") {
      inTranslations = true;
    } else if (inTranslations) {
      std::string key;
      std::string value;
      if (parseTranslationLine(line, key, value)) loaded.emplace_back(key, value);
    } else if (content.rfind("name:", 0) == 0) {
      parseScalar(content.substr(5), name);
    }
    line.clear();
  }
  if (!line.empty()) {
    const std::string content = trim(line);
    if (inTranslations) {
      std::string key;
      std::string value;
      if (parseTranslationLine(line, key, value)) loaded.emplace_back(key, value);
    } else if (content.rfind("name:", 0) == 0) {
      parseScalar(content.substr(5), name);
    }
  }
  file.close();
  return true;
}

const char* findTranslation(const char* key) {
  if (!key || key[0] == '\0') return nullptr;
  for (const Translation& translation : translations) {
    if (translation.key == key) return translation.value.c_str();
  }
  return nullptr;
}

const char* findFallbackKey(const char* text) {
  if (!text) return nullptr;
  for (const FallbackKey& fallback : kFallbackKeys) {
    if (std::strcmp(fallback.text, text) == 0) return fallback.key;
  }
  return nullptr;
}

bool validCode(const char* code) {
  if (!code || code[0] == '\0') return true;
  const size_t length = std::strlen(code);
  if (length > 32 || !std::isalnum(static_cast<unsigned char>(code[0]))) return false;
  for (size_t i = 0; i < length; ++i) {
    const unsigned char c = static_cast<unsigned char>(code[i]);
    if (!std::isalnum(c) && c != '-' && c != '_') return false;
  }
  return true;
}

bool loadActive(const std::string& code) {
  if (code.empty()) {
    translations.clear();
    activeCode.clear();
    activeName.clear();
    initialized = true;
    return true;
  }

  TranslationVector loaded;
  std::string name;
  if (!loadLanguageFile(code, loaded, name)) return false;
  translations = std::move(loaded);
  activeCode = code;
  activeName = name.empty() ? code : name;
  initialized = true;
  return true;
}

}

void LanguageManager::initialize() {
  if (initialized && activeCode == SETTINGS.languageCode) return;
  if (SETTINGS.languageCode[0] == '\0') {
    loadActive("");
    return;
  }
  if (!loadActive(SETTINGS.languageCode)) {

    SETTINGS.languageCode[0] = '\0';
    loadActive("");
  }
}

bool LanguageManager::setLanguage(const char* code) {
  if (!validCode(code)) return false;
  const std::string requested = code ? code : "";
  if (!requested.empty() && !isInstalled(requested.c_str())) return false;
  if (!loadActive(requested)) return false;

  std::strncpy(SETTINGS.languageCode, requested.c_str(), sizeof(SETTINGS.languageCode) - 1);
  SETTINGS.languageCode[sizeof(SETTINGS.languageCode) - 1] = '\0';
  SETTINGS.saveToFile();
  return true;
}

const char* LanguageManager::activeLanguageCode() {
  initialize();
  return activeCode.c_str();
}

const char* LanguageManager::activeLanguageName() {
  initialize();
  return activeName.c_str();
}

bool LanguageManager::isInstalled(const char* code) {
  if (!validCode(code) || !code || code[0] == '\0' || !SdMan.ready()) return false;
  const std::string path = "/.system/lang/" + std::string(code) + "/translate.yml";
  SdIoMutex::Lock ioLock;
  return SdMan.exists(path.c_str());
}

std::vector<LanguageManager::LanguageInfo> LanguageManager::installedLanguages() {
  std::vector<LanguageInfo> result;
  result.push_back({"", "English"});
  if (!SdMan.ready()) return result;

  FsFile root = SdMan.open("/.system/lang");
  if (!root || !root.isDirectory()) return result;

  for (FsFile entry = root.openNextFile(); entry; entry = root.openNextFile()) {
    if (!entry.isDirectory()) continue;
    char entryName[128] = {0};
    entry.getName(entryName, sizeof(entryName));
    std::string code = entryName;
    const size_t slash = code.find_last_of('/');
    if (slash != std::string::npos) code = code.substr(slash + 1);
    if (!validCode(code.c_str()) || code.empty()) continue;

    TranslationVector ignored;
    std::string name;
    if (!loadLanguageFile(code, ignored, name)) continue;
    result.push_back({code, name.empty() ? code : name});
  }

  std::sort(result.begin() + 1, result.end(), [](const LanguageInfo& a, const LanguageInfo& b) {
    return a.code < b.code;
  });
  return result;
}

std::string LanguageManager::languageNameForCode(const char* code) {
  const std::string requested = code ? code : "";
  if (requested.empty()) return "English";
  for (const LanguageInfo& language : installedLanguages()) {
    if (language.code == requested) return language.name;
  }
  return requested;
}

void LanguageManager::setBookLanguage(const char* code) {
  const std::string requested = code ? code : "";
  bookCode = validCode(requested.c_str()) ? requested : "";
}

const char* LanguageManager::bookLanguageCode() {
  initialize();
  return bookCode.empty() ? activeCode.c_str() : bookCode.c_str();
}

const char* LanguageManager::translateText(const char* englishText) {
  if (!englishText) return englishText;
  initialize();
  if (activeCode.empty()) return englishText;


  if (const char* translated = findTranslation(englishText)) return translated;
  if (const char* key = findFallbackKey(englishText)) {
    if (const char* translated = findTranslation(key)) return translated;
  }
  return englishText;
}
