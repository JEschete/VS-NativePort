#include <gtk/gtk.h>

#include <cstdio>
#include <expected>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "Platform/AtomicFile.hpp"
#include "Platform/Enhancements.hpp"
#include "nlohmann/json.hpp"

namespace {
namespace fs = std::filesystem;
namespace platform = VS::Platform;
using Json = nlohmann::json;

struct Profile {
  fs::path data;
  fs::path saves;
  bool enhanced = false;
};

std::expected<Profile, std::string> LoadProfile(const fs::path& state) {
  const auto path = state / "launcher.json";
  std::error_code error;
  if (!fs::exists(path, error)) {
    if (error) return std::unexpected(error.message());
    return Profile{state / "data", state / "saves"};
  }
  std::ifstream input(path);
  const auto value = Json::parse(input, nullptr, false);
  if (!value.is_object() || !value.contains("version") ||
      value.at("version") != 1 || !value.contains("preset") ||
      (value.at("preset") != "enhanced" && value.at("preset") != "vanilla")) {
    return std::unexpected("Invalid launcher settings: " + path.string());
  }
  for (const auto* key : {"data", "saves"}) {
    const auto it = value.find(key);
    if (it == value.end() || !it->is_string()) {
      return std::unexpected("Missing launcher path in " + path.string());
    }
    const auto& text = it->get_ref<const std::string&>();
    if (!fs::path(text).is_absolute() || text.contains('\0')) {
      return std::unexpected("Invalid launcher path in " + path.string());
    }
  }
  return Profile{value.at("data").get<std::string>(),
                 value.at("saves").get<std::string>(),
                 value.at("preset") == "enhanced"};
}

GtkWidget* Label(const char* text) {
  auto* label = gtk_label_new(text);
  gtk_label_set_xalign(GTK_LABEL(label), 0);
  return label;
}

void Append(GtkWidget* box, GtkWidget* widget) {
  gtk_box_append(GTK_BOX(box), widget);
}

enum class Step {
  kIdle,
  kChooseData,
  kChooseSaves,
  kChooseCue,
  kImport,
  kPlay
};

struct Launcher {
  fs::path bin;
  fs::path state;
  Profile profile;
  GtkWindow* window = nullptr;
  GtkWidget* form = nullptr;
  GtkWidget* data_label = nullptr;
  GtkWidget* saves_label = nullptr;
  GtkWidget* display = nullptr;
  GtkWidget* choices = nullptr;
  GtkWidget* play = nullptr;
  GtkWidget* message = nullptr;
  GtkWidget* spinner = nullptr;
  Step step = Step::kIdle;
  bool valid = false;
  std::vector<platform::DisplaySetting> settings;
  std::vector<GtkDropDown*> menus;

  fs::path Preferences() const {
    return state / "config" / "enhancements.json";
  }

  void Status(const std::string& text) const {
    gtk_label_set_text(GTK_LABEL(message), text.c_str());
  }

  void Busy(Step next) {
    step = next;
    gtk_widget_set_sensitive(form, next == Step::kIdle);
    gtk_spinner_set_spinning(GTK_SPINNER(spinner), next == Step::kImport);
  }

  template <Step request>
  GtkWidget* Folder(const char* title) {
    auto* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    auto* names = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
    auto* label = Label("");
    gtk_widget_set_hexpand(names, true);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_MIDDLE);
    gtk_widget_add_css_class(label, "dim-label");
    Append(names, Label(title));
    Append(names, label);
    Append(row, names);
    auto* button = gtk_button_new_with_label("Choose...");
    g_signal_connect(
        button, "clicked",
        G_CALLBACK(+[](GtkButton*, Launcher* app) { app->Choose(request); }),
        this);
    Append(row, button);
    Append(form, row);
    return label;
  }

  void Refresh(bool reload_display = true) {
    gtk_label_set_text(GTK_LABEL(data_label), profile.data.c_str());
    gtk_label_set_text(GTK_LABEL(saves_label), profile.saves.c_str());
    std::error_code error;
    const bool exists = fs::exists(profile.data, error);
    const bool ready =
        exists && fs::is_regular_file(profile.data / "files.tsv", error);
    gtk_button_set_label(GTK_BUTTON(play),
                         exists ? "Play" : "Prepare from CUE and play...");
    if (exists && !ready) {
      Status(
          "Select a prepared game folder containing files.tsv. Existing files "
          "will not be replaced.");
    } else if (error) {
      Status(error.message());
    } else {
      Status(ready ? "Ready to play."
                   : "Choose an existing data folder or prepare your USA disc "
                     "from a CUE and BIN.");
    }
    gtk_widget_set_visible(display, profile.enhanced);
    valid = !error && (!exists || ready);
    gtk_widget_set_sensitive(play, valid);
    if (!profile.enhanced || (!reload_display && !menus.empty())) return;
    while (auto* child = gtk_widget_get_first_child(choices)) {
      gtk_box_remove(GTK_BOX(choices), child);
    }
    menus.clear();
    auto loaded = platform::LoadDisplayPreferences(Preferences());
    if (!loaded) {
      valid = false;
      gtk_widget_set_sensitive(play, false);
      Status("Cannot load Enhanced settings: " + loaded.error());
      return;
    }
    settings = *std::move(loaded);
    for (const auto& setting : settings) {
      auto* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
      auto* label = Label(setting.label.data());
      gtk_widget_set_hexpand(label, true);
      Append(row, label);
      std::vector<const char*> labels;
      for (const auto& item : setting.choices)
        labels.push_back(item.label.data());
      labels.push_back(nullptr);
      auto* menu = gtk_drop_down_new_from_strings(labels.data());
      menus.push_back(GTK_DROP_DOWN(menu));
      gtk_drop_down_set_selected(menus.back(),
                                 static_cast<guint>(setting.selected));
      Append(row, menu);
      Append(choices, row);
    }
  }

  bool Save() {
    std::error_code error;
    fs::create_directories(profile.saves, error);
    if (error) {
      Status("Cannot prepare save folder: " + error.message());
      return false;
    }
    if (profile.enhanced) {
      for (std::size_t i = 0; i < settings.size(); ++i) {
        settings[i].selected = gtk_drop_down_get_selected(menus.at(i));
      }
      if (auto saved =
              platform::SaveDisplayPreferences(Preferences(), settings);
          !saved) {
        Status("Cannot save display settings: " + saved.error());
        return false;
      }
    }
    const Json value{{"version", 1},
                     {"data", profile.data.string()},
                     {"saves", profile.saves.string()},
                     {"preset", profile.enhanced ? "enhanced" : "vanilla"}};
    const auto saved =
        platform::WriteFileAtomically(state / "launcher.json", value.dump(2));
    if (!saved) Status(saved.error());
    return saved.has_value();
  }

  void Start(Step next, const std::vector<std::string>& args) {
    const bool importing = next == Step::kImport;
    const auto log = state / (importing ? "setup.log" : "game.log");
    auto* launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDERR_MERGE);
    g_subprocess_launcher_set_stdout_file_path(launcher, log.c_str());
    const auto lib = bin.parent_path() / "lib";
    std::error_code error;
    if (fs::is_directory(lib, error)) {
      const char* prior = g_getenv("LD_LIBRARY_PATH");
      const auto paths =
          lib.string() + (prior && *prior ? std::string(":") + prior : "");
      g_subprocess_launcher_setenv(launcher, "LD_LIBRARY_PATH", paths.c_str(),
                                   true);
    }
    std::vector<const char*> argv;
    for (const auto& arg : args) argv.push_back(arg.c_str());
    argv.push_back(nullptr);
    GError* failure = nullptr;
    auto* child = g_subprocess_launcher_spawnv(launcher, argv.data(), &failure);
    g_object_unref(launcher);
    if (!child) {
      Status(failure->message);
      g_error_free(failure);
      return;
    }
    Busy(next);
    Status(
        importing
            ? "Preparing and checking game data. This can take several minutes."
            : "Game running. Exit the game to return here.");
    if (!importing) gtk_widget_set_visible(GTK_WIDGET(window), false);
    g_subprocess_wait_check_async(child, nullptr, Finished, this);
    g_object_unref(child);
  }

  static void Finished(GObject* child, GAsyncResult* result, gpointer data) {
    auto& app = *static_cast<Launcher*>(data);
    const bool importing = app.step == Step::kImport;
    app.Busy(Step::kIdle);
    GError* error = nullptr;
    if (!g_subprocess_wait_check_finish(G_SUBPROCESS(child), result, &error)) {
      const auto log = app.state / (importing ? "setup.log" : "game.log");
      app.Status(std::string(error->message) + ". See " + log.string());
      g_error_free(error);
    } else {
      app.Refresh();
      if (importing && app.valid) {
        app.LaunchGame();
        return;
      }
    }
    gtk_window_present(app.window);
  }

  void LaunchGame() {
    std::error_code error;
    if (!fs::is_regular_file(profile.data / "files.tsv", error)) {
      Status(
          "No prepared data here. Select the folder containing files.tsv. "
          "Existing files were not replaced.");
      return;
    }
    std::vector<std::string> args{(bin / "VS.Desktop").string(), "--data",
                                  profile.data.string(), "--save-dir",
                                  profile.saves.string()};
    if (profile.enhanced) {
      args.insert(args.end(), {"--enhanced", "--enhancement-config",
                               Preferences().string()});
    }
    Start(Step::kPlay, args);
  }

  void Play() {
    if (step != Step::kIdle || !valid) return;
    std::error_code error;
    if (fs::exists(profile.data, error)) {
      if (Save()) LaunchGame();
    } else if (error) {
      Status(error.message());
    } else {
      Choose(Step::kChooseCue);
    }
  }

  static void Chosen(GObject* source, GAsyncResult* result, gpointer data) {
    auto& app = *static_cast<Launcher*>(data);
    auto* dialog = GTK_FILE_DIALOG(source);
    const auto request = app.step;
    app.Busy(Step::kIdle);
    GError* error = nullptr;
    auto* file =
        request == Step::kChooseCue
            ? gtk_file_dialog_open_finish(dialog, result, &error)
            : gtk_file_dialog_select_folder_finish(dialog, result, &error);
    if (!file) {
      if (!g_error_matches(error, GTK_DIALOG_ERROR,
                           GTK_DIALOG_ERROR_DISMISSED)) {
        app.Status(error->message);
      }
      g_error_free(error);
      return;
    }
    auto* path = g_file_get_path(file);
    g_object_unref(file);
    if (!path || !g_utf8_validate(path, -1, nullptr)) {
      g_free(path);
      app.Status("Choose a local file or folder with a UTF-8 name.");
      return;
    }
    const fs::path selected(path);
    g_free(path);
    if (request == Step::kChooseCue) {
      if (app.Save()) {
        app.Start(
            Step::kImport,
            {(app.bin / "VS.Extract").string(), "pipeline", selected.string(),
             (app.state / "disc-stage").string(), app.profile.data.string()});
      }
    } else {
      (request == Step::kChooseData ? app.profile.data : app.profile.saves) =
          selected;
      app.Refresh(false);
    }
  }

  void Choose(Step request) {
    Busy(request);
    auto* dialog = gtk_file_dialog_new();
    if (request == Step::kChooseCue) {
      gtk_file_dialog_set_title(dialog, "Choose your USA SLUS-01040 CUE file");
      gtk_file_dialog_open(dialog, window, nullptr, Chosen, this);
    } else {
      gtk_file_dialog_set_title(dialog, request == Step::kChooseData
                                            ? "Select prepared game data"
                                            : "Select the save folder");
      gtk_file_dialog_select_folder(dialog, window, nullptr, Chosen, this);
    }
    g_object_unref(dialog);
  }

  void Build(GtkApplication* application) {
    window = GTK_WINDOW(gtk_application_window_new(application));
    gtk_window_set_title(window, "Vagrant Story Native");
    gtk_window_set_default_size(window, 570, -1);
    g_signal_connect(window, "close-request",
                     G_CALLBACK(+[](GtkWindow*, Launcher* app) -> gboolean {
                       return app->step != Step::kIdle;
                     }),
                     this);
    auto* root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    constexpr int kMargin = 22;
    gtk_widget_set_margin_top(root, kMargin);
    gtk_widget_set_margin_bottom(root, kMargin);
    gtk_widget_set_margin_start(root, kMargin);
    gtk_widget_set_margin_end(root, kMargin);
    gtk_window_set_child(window, root);
    form = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    Append(root, form);
    auto* title = Label("Vagrant Story Native");
    gtk_widget_add_css_class(title, "title-1");
    Append(form, title);
    const char* modes[] = {"Vanilla", "Enhanced", nullptr};
    auto* mode = gtk_drop_down_new_from_strings(modes);
    Append(form, mode);
    display = gtk_expander_new("Display settings");
    choices = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    auto* scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scroll),
                                               200);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), choices);
    gtk_expander_set_child(GTK_EXPANDER(display), scroll);
    Append(form, display);
    data_label = Folder<Step::kChooseData>("Game data");
    saves_label = Folder<Step::kChooseSaves>("Save folder");
    play = gtk_button_new();
    gtk_widget_add_css_class(play, "suggested-action");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(play), "app.play");
    Append(form, play);
    auto* status = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    spinner = gtk_spinner_new();
    message = Label("");
    gtk_label_set_wrap(GTK_LABEL(message), true);
    gtk_label_set_wrap_mode(GTK_LABEL(message), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_selectable(GTK_LABEL(message), true);
    Append(status, spinner);
    Append(status, message);
    Append(root, status);
    const auto loaded = LoadProfile(state);
    if (!loaded) {
      gtk_widget_set_sensitive(form, false);
      Status(loaded.error());
      return;
    }
    profile = *loaded;
    gtk_drop_down_set_selected(GTK_DROP_DOWN(mode), profile.enhanced ? 1 : 0);
    g_signal_connect(
        mode, "notify::selected",
        G_CALLBACK(+[](GtkDropDown* list, GParamSpec*, Launcher* app) {
          app->profile.enhanced = gtk_drop_down_get_selected(list) == 1;
          app->Refresh();
        }),
        this);
    Refresh();
  }
};
}  // namespace

int main(int argc, char** argv) {
  Launcher app;
  std::error_code error;
  app.bin = fs::read_symlink("/proc/self/exe", error).parent_path();
  if (!error) {
    app.state = fs::path(g_get_user_data_dir()) / "VS-NativePort";
    fs::create_directories(app.state, error);
  }
  if (error) {
    std::fprintf(stderr, "Cannot initialize launcher: %s\n",
                 error.message().c_str());
    return 1;
  }
  auto* application = gtk_application_new("io.github.JEschete.VSNativePort",
                                          G_APPLICATION_DEFAULT_FLAGS);
  auto* play = g_simple_action_new("play", nullptr);
  g_signal_connect(play, "activate",
                   G_CALLBACK(+[](GSimpleAction*, GVariant*, Launcher* app) {
                     app->Play();
                   }),
                   &app);
  g_action_map_add_action(G_ACTION_MAP(application), G_ACTION(play));
  g_object_unref(play);
  g_signal_connect(application, "activate",
                   G_CALLBACK(+[](GtkApplication* instance, Launcher* app) {
                     if (!app->window) app->Build(instance);
                     gtk_window_present(app->window);
                   }),
                   &app);
  const int status = g_application_run(G_APPLICATION(application), argc, argv);
  g_object_unref(application);
  return status;
}
