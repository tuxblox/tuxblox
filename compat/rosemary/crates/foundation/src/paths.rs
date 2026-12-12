use objc::object::Id;

/// The directory a search-path constant names, relative to a domain's root.
///
/// `None` for a constant this tree cannot place. Named rather than guessed at:
/// a wrong directory here is a save file written somewhere the guest will not
/// look for it again.
fn relative(directory: u64) -> Option<&'static str> {
    Some(match directory {
        1 => "Applications",
        3 => "Developer/Applications",
        4 => "Applications/Utilities",
        5 => "Library",
        6 => "Developer",
        8 => "Library/Documentation",
        9 => "Documents",
        11 => "Library/Autosave Information",
        12 => "Desktop",
        13 => "Library/Caches",
        14 => "Library/Application Support",
        15 => "Downloads",
        16 => "Library/Input Methods",
        17 => "Movies",
        18 => "Music",
        19 => "Pictures",
        20 => "Library/PrinterDescriptions",
        22 => "Library/PreferencePanes",
        _ => return None,
    })
}

/// The root of each domain in `mask`, in the order Apple returns them.
///
/// Guest paths throughout - `/System`, `/Network` and the guest's own home -
/// because these are answers a guest is given, not files this crate opens.
///
/// `expand` false keeps the user domain's tilde, which is the whole point of
/// that argument: a caller passing false means to store the path, not open it.
fn roots(mask: u64, expand: bool) -> Vec<String> {
    let mut out = Vec::new();
    if mask & 1 != 0 {
        out.push(match expand {
            true => crate::home_directory(),
            false => "~".to_string(),
        });
    }
    if mask & 2 != 0 {
        out.push(String::new());
    }
    if mask & 4 != 0 {
        out.push("/Network".to_string());
    }
    if mask & 8 != 0 {
        out.push("/System".to_string());
    }
    out
}

/// The absolute paths a search-path constant names in each domain of `mask`.
///
/// The same answer [`search_path`] gives with `expand` true, as strings rather
/// than as objects - which is what the `NSURL` forms on `NSFileManager` need,
/// and the reason this is one function rather than two tables that could drift.
pub(crate) fn directory_paths(directory: u64, mask: u64) -> Vec<String> {
    let Some(relative) = relative(directory) else {
        return Vec::new();
    };
    roots(mask, true)
        .into_iter()
        .map(|root| format!("{root}/{relative}"))
        .collect()
}

/// `NSArray *NSSearchPathForDirectoriesInDomains(NSSearchPathDirectory,
/// NSSearchPathDomainMask, BOOL)`.
///
/// A directory this tree cannot place gives an empty array, which is what Apple
/// gives for one that does not exist in the requested domain - a caller already
/// has to handle it, and it leaves the program to say what it wanted rather than
/// sending it to the wrong place.
unsafe extern "C" fn search_path(directory: u64, mask: u64, expand: u8) -> Id {
    let paths: Vec<String> = match relative(directory) {
        Some(relative) => roots(mask, expand != 0)
            .into_iter()
            .map(|root| format!("{root}/{relative}"))
            .collect(),
        None => Vec::new(),
    };
    let objects: Vec<corefoundation::base::CFTypeRef> = paths
        .iter()
        .map(|p| corefoundation::string::from_bytes(p.as_bytes(), false))
        .collect();
    let array = corefoundation::collections::new_array(
        &objects,
        corefoundation::callbacks::Policy::from_type_callbacks(),
        false,
    );
    for object in objects {
        // SAFETY: a string this function made and the array has retained.
        unsafe { corefoundation::api::CFRelease(object) };
    }
    // SAFETY: a fresh array.
    unsafe { corefoundation::api::CFAutorelease(array) as Id }
}

unsafe extern "C" fn home_directory() -> Id {
    crate::string::from_str(&crate::home_directory())
}

/// The `~/Library` subdirectories every Mac ships, created if this host has not
/// got them.
///
/// The list is what a guest may assume rather than everything Apple ships: an
/// unused directory created here costs an empty directory, and a missing one
/// costs a failure the guest reports as something else.
///
/// Created at their *host* spelling: under a prefix these belong to the
/// prefix's own home, not to the host's.
#[cfg(not(target_os = "macos"))]
pub fn ensure_standard_directories() {
    let home = crate::host_home_directory();
    for relative in [
        "Library/Application Support",
        "Library/Caches",
        "Library/Logs",
        "Library/Preferences",
        "Library/Saved Application State",
    ] {
        let _ = std::fs::create_dir_all(home.join(relative));
    }
    link_host_folders(&home);
}

/// The guest home folders that are really the desktop's own, each with the
/// key the desktop records it under and the English name to fall back on.
///
/// A Mac keeps videos in `Movies` and the desktop keeps them in `Videos`, so
/// the two names are not always the same one.
#[cfg(not(target_os = "macos"))]
const HOST_FOLDERS: &[(&str, &str, &str)] = &[
    ("Pictures", "XDG_PICTURES_DIR", "Pictures"),
    ("Movies", "XDG_VIDEOS_DIR", "Videos"),
];

/// Point the guest home's media folders at the desktop's own.
///
/// A screenshot or a recording a guest saves goes to `~/Pictures` or
/// `~/Movies`, which under a prefix are directories nobody but the guest ever
/// opens. The links put them where the user already looks, and leave the guest
/// the paths it asked for.
///
/// Only under a prefix: without one the guest's home is this host's own, and
/// there is nothing to bridge.
#[cfg(not(target_os = "macos"))]
fn link_host_folders(guest_home: &std::path::Path) {
    if prefix::ns::current().is_none() {
        return;
    }
    let host_home = std::path::PathBuf::from(prefix::ns::host_home_directory());
    for (guest, key, english) in HOST_FOLDERS {
        if let Some(host) = host_user_directory(&host_home, key, english) {
            link_host_folder(&guest_home.join(guest), &host, guest);
        }
    }
}

/// Make `link` a symbolic link to `host`, moving anything already there across.
#[cfg(not(target_os = "macos"))]
fn link_host_folder(link: &std::path::Path, host: &std::path::Path, name: &str) {
    if link == host {
        return;
    }
    match std::fs::read_link(link) {
        Ok(target) if target == host => return,
        Ok(_) => {
            let _ = std::fs::remove_file(link);
        }
        // A real directory, from a guest that saved there before this ran.
        Err(_) if link.is_dir() => {
            if !drain_into(link, host) {
                eprintln!(
                    "rosemary: keeping the home's own {name}: something in it could not be moved to {}",
                    host.display()
                );
                return;
            }
        }
        Err(_) => {}
    }
    if let Err(e) = std::os::unix::fs::symlink(host, link) {
        eprintln!(
            "rosemary: could not point the home's {name} at {}: {e}",
            host.display()
        );
    }
}

/// Where the desktop keeps one of its own folders, read from its
/// `user-dirs.dirs` so that a translated folder name is followed rather than
/// guessed at.
///
/// `None` when the desktop names the home folder itself, which the
/// specification uses to mean there is no such folder, and when the folder is
/// not there: a link to a directory the user has not got would answer every
/// save with `ENOENT`.
#[cfg(not(target_os = "macos"))]
fn host_user_directory(
    home: &std::path::Path,
    key: &str,
    english: &str,
) -> Option<std::path::PathBuf> {
    let text = std::fs::read_to_string(home.join(".config/user-dirs.dirs")).unwrap_or_default();
    // The last assignment wins, as it would for the shell that reads the file.
    let value = text
        .lines()
        .map(str::trim)
        .filter(|line| !line.starts_with('#'))
        .filter_map(|line| line.strip_prefix(key)?.strip_prefix('='))
        .map(|value| value.trim_matches('"').trim_end_matches('/'))
        .next_back();
    let directory = match value {
        Some(value) => match value.strip_prefix("$HOME") {
            Some(rest) => home.join(rest.trim_start_matches('/')),
            None => std::path::PathBuf::from(value),
        },
        None => home.join(english),
    };
    let usable = directory.is_absolute() && directory != home && directory.is_dir();
    usable.then_some(directory)
}

/// Move everything in `from` into `to`, then remove `from`, for a directory
/// about to become a link to it.
///
/// Two directories of the same name are merged, because that is the ordinary
/// case and not a clash: the Windows side of TuxBlox points its own pictures
/// folder at the same place, so `Roblox` is already there. A file is never
/// written over, and one entry that cannot move leaves `from` a directory and
/// means it has to stay one, because the link would hide the rest of it.
///
/// shortcut: entries are renamed, so a pictures folder on another filesystem
/// keeps whatever the guest had already saved; copy them across if that turns
/// up in practice.
#[cfg(not(target_os = "macos"))]
fn drain_into(from: &std::path::Path, to: &std::path::Path) -> bool {
    let Ok(entries) = std::fs::read_dir(from) else {
        return false;
    };
    let mut emptied = true;
    for entry in entries.flatten() {
        let source = entry.path();
        let destination = to.join(entry.file_name());
        let directories = || {
            std::fs::symlink_metadata(&source).is_ok_and(|m| m.is_dir())
                && std::fs::symlink_metadata(&destination).is_ok_and(|m| m.is_dir())
        };
        let moved = match std::fs::symlink_metadata(&destination).is_ok() {
            true if directories() => drain_into(&source, &destination),
            true => false,
            false => std::fs::rename(&source, &destination).is_ok(),
        };
        if !moved {
            emptied = false;
        }
    }
    emptied && std::fs::remove_dir(from).is_ok()
}

unsafe extern "C" fn temporary_directory() -> Id {
    // Apple's ends in a separator, and a caller that concatenates rather than
    // using `-stringByAppendingPathComponent:` depends on it.
    // The host's TMPDIR may sit below a private shell directory that the
    // guest prefix does not contain.
    // TODO: make this read the guest's environ block incase they set TMPDIR
    // themselves
    crate::string::from_str("/tmp/")
}

exports::exports! {
    functions {
        "NSSearchPathForDirectoriesInDomains" => search_path,
        "NSHomeDirectory" => home_directory,
        "NSTemporaryDirectory" => temporary_directory,
    }
}

#[cfg(all(test, not(target_os = "macos")))]
mod tests {
    use super::*;
    use std::path::PathBuf;

    fn scratch(test: &str) -> PathBuf {
        let home =
            std::env::temp_dir().join(format!("rosemary-paths-{test}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&home);
        std::fs::create_dir_all(home.join(".config")).expect("a fixture home");
        home
    }

    fn user_dirs(home: &std::path::Path, contents: &str) {
        std::fs::write(home.join(".config/user-dirs.dirs"), contents).expect("user-dirs.dirs");
    }

    #[test]
    fn a_translated_folder_is_followed() {
        let home = scratch("translated");
        std::fs::create_dir(home.join("Resimler")).unwrap();
        std::fs::create_dir(home.join("Videolar")).unwrap();
        user_dirs(
            &home,
            "# created by xdg-user-dirs-update\n\
             XDG_PICTURES_DIR=\"$HOME/Resimler\"\n\
             XDG_VIDEOS_DIR=\"$HOME/Videolar\"\n",
        );
        assert_eq!(
            host_user_directory(&home, "XDG_PICTURES_DIR", "Pictures"),
            Some(home.join("Resimler"))
        );
        // A Mac's Movies folder is the desktop's Videos one.
        assert_eq!(
            host_user_directory(&home, "XDG_VIDEOS_DIR", "Videos"),
            Some(home.join("Videolar"))
        );
        let _ = std::fs::remove_dir_all(&home);
    }

    #[test]
    fn every_listed_folder_names_a_key_and_an_english_fallback() {
        let home = scratch("fallback");
        for (_, _, english) in HOST_FOLDERS {
            std::fs::create_dir(home.join(english)).unwrap();
        }
        // No user-dirs.dirs at all: each falls back to its English name.
        for (_, key, english) in HOST_FOLDERS {
            assert_eq!(
                host_user_directory(&home, key, english),
                Some(home.join(english)),
                "{key}"
            );
        }
        let _ = std::fs::remove_dir_all(&home);
    }

    #[test]
    fn the_home_itself_and_a_folder_that_is_not_there_are_refused() {
        let home = scratch("refused");
        let pictures = |home: &std::path::Path| host_user_directory(home, "XDG_PICTURES_DIR", "Pictures");
        user_dirs(&home, "XDG_PICTURES_DIR=\"$HOME/\"\n");
        assert_eq!(pictures(&home), None);

        user_dirs(&home, "XDG_PICTURES_DIR=\"$HOME/Gone\"\n");
        assert_eq!(pictures(&home), None);

        // No file at all falls back to the English name, which is there.
        std::fs::remove_file(home.join(".config/user-dirs.dirs")).unwrap();
        std::fs::create_dir(home.join("Pictures")).unwrap();
        assert_eq!(pictures(&home), Some(home.join("Pictures")));
        let _ = std::fs::remove_dir_all(&home);
    }

    #[test]
    fn draining_moves_a_guest_folder_across_but_never_over_the_user_s_own_file() {
        let home = scratch("drain");
        let host = home.join("Pictures");
        let guest = home.join("guest-Pictures");
        std::fs::create_dir_all(guest.join("Roblox")).unwrap();
        std::fs::write(guest.join("Roblox/shot.png"), b"shot").unwrap();
        std::fs::create_dir(&host).unwrap();
        assert!(drain_into(&guest, &host));
        assert!(!guest.exists());
        assert_eq!(std::fs::read(host.join("Roblox/shot.png")).unwrap(), b"shot");

        std::fs::create_dir(&guest).unwrap();
        std::fs::write(guest.join("Roblox"), b"a clash").unwrap();
        assert!(!drain_into(&guest, &host));
        assert!(guest.join("Roblox").is_file());
        assert!(host.join("Roblox").is_dir());
        std::fs::remove_file(guest.join("Roblox")).unwrap();

        // The folder the Windows side already points here is merged, not refused.
        std::fs::create_dir(guest.join("Roblox")).unwrap();
        std::fs::write(guest.join("Roblox/later.png"), b"later").unwrap();
        assert!(drain_into(&guest, &host));
        assert!(!guest.exists());
        assert_eq!(std::fs::read(host.join("Roblox/shot.png")).unwrap(), b"shot");
        assert_eq!(
            std::fs::read(host.join("Roblox/later.png")).unwrap(),
            b"later"
        );
        let _ = std::fs::remove_dir_all(&home);
    }
}
