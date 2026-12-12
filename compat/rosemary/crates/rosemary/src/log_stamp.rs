use std::io::{Read, Write};
use std::os::fd::{FromRawFd, IntoRawFd, OwnedFd};

// Every line this runtime writes goes through fd 2, so stamping there costs one
// place instead of the hundreds that produce them.
pub(crate) fn install() {
    if std::env::var_os("ROSEMARY_LOG_PLAIN").is_some() {
        return;
    }
    let Some((reader, real)) = redirect_stderr() else {
        return;
    };
    let _ = std::thread::Builder::new()
        .name("rosemary:log".to_owned())
        .spawn(move || stamp(reader, real));
}

fn redirect_stderr() -> Option<(OwnedFd, OwnedFd)> {
    // SAFETY: duplicating and replacing this process's own stderr.
    unsafe {
        let real = libc::dup(libc::STDERR_FILENO);
        if real < 0 {
            return None;
        }
        let mut ends = [0; 2];
        if libc::pipe(ends.as_mut_ptr()) != 0 {
            libc::close(real);
            return None;
        }
        if libc::dup2(ends[1], libc::STDERR_FILENO) < 0 {
            libc::close(real);
            libc::close(ends[0]);
            libc::close(ends[1]);
            return None;
        }
        libc::close(ends[1]);
        Some((OwnedFd::from_raw_fd(ends[0]), OwnedFd::from_raw_fd(real)))
    }
}

fn stamp(reader: OwnedFd, real: OwnedFd) {
    // SAFETY: each descriptor is owned here and handed over exactly once.
    let mut reader = unsafe { std::fs::File::from_raw_fd(reader.into_raw_fd()) };
    let mut out = unsafe { std::fs::File::from_raw_fd(real.into_raw_fd()) };

    let mut pending = Vec::new();
    let mut buffer = [0u8; 4096];
    while let Ok(got) = reader.read(&mut buffer) {
        if got == 0 {
            break;
        }
        pending.extend_from_slice(&buffer[..got]);
        while let Some(end) = pending.iter().position(|byte| *byte == b'\n') {
            let line: Vec<u8> = pending.drain(..=end).take(end).collect();
            write_line(&mut out, &line);
        }
    }
    if !pending.is_empty() {
        write_line(&mut out, &pending);
    }
}

fn write_line(out: &mut std::fs::File, line: &[u8]) {
    if !already_stamped(line) {
        let _ = out.write_all(head().as_bytes());
    }
    let _ = out.write_all(line);
    let _ = out.write_all(b"\n");
}

// Roblox stamps its own lines, and the launcher matches its exit markers from the line start.
fn already_stamped(line: &[u8]) -> bool {
    if line.starts_with(b"TUXBLOX_") {
        return true;
    }
    line.len() > 4 && line[4] == b'-' && line[..4].iter().all(u8::is_ascii_digit)
}

// The shape the launcher's log view recognises, which is Roblox's own.
fn head() -> String {
    let now = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap_or_default();
    let seconds = now.as_secs() as libc::time_t;
    let mut parts: libc::tm = unsafe { std::mem::zeroed() };
    // SAFETY: both pointers are to locals that outlive the call.
    if unsafe { libc::gmtime_r(&seconds, &mut parts) }.is_null() {
        return String::new();
    }
    format!(
        "{:04}-{:02}-{:02}T{:02}:{:02}:{:02}.{:03}Z ",
        parts.tm_year + 1900,
        parts.tm_mon + 1,
        parts.tm_mday,
        parts.tm_hour,
        parts.tm_min,
        parts.tm_sec,
        now.subsec_millis()
    )
}
