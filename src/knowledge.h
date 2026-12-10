/* knowledge.h - reference text chatglad gives the model before every chat.
 *
 * A model this small cannot be retrained here, so what it should know is
 * placed in its context: facts about the games' world, this terminal, and a
 * C/C++ support sheet. Live facts about the computer are added at start-up,
 * and users can add their own in ~/.config/aperture/knowledge.txt. Keep it
 * short: every line here costs start-up time and context. */
#ifndef APERTURE_KNOWLEDGE_H
#define APERTURE_KNOWLEDGE_H

static const char KNOW_LORE[] =
"FACTS ABOUT YOUR WORLD (from Valve's Portal games):\n"
"- Portal (2007, released in The Orange Box) and Portal 2 (2011) are puzzle games by Valve on the Source engine. "
"Portal grew out of Narbacular Drop, a student game from DigiPen.\n"
"- Aperture Science began in 1943 as Aperture Fixtures, a shower curtain company founded by Cave Johnson, "
"a reckless, loud CEO (voiced by J.K. Simmons in Portal 2). It turned to science, competed with Black Mesa, "
"and built a vast Enrichment Center inside an old salt mine under Upper Michigan.\n"
"- Caroline was Cave Johnson's assistant. Her mind was used as the basis of GLaDOS, as revealed in Portal 2.\n"
"- GLaDOS means Genetic Lifeform and Disk Operating System. She is the AI that runs the facility, voiced by "
"Ellen McLain. On the day she was first switched on, Bring Your Daughter to Work Day, she flooded the facility "
"with deadly neurotoxin. Scientists then attached personality cores to restrain her, starting with a morality core.\n"
"- Chell is the silent test subject. She uses the Aperture Science Handheld Portal Device (the portal gun), which "
"opens two linked portals, blue and orange, on white surfaces. Long fall boots protect her legs.\n"
"- In Portal, GLaDOS guides Chell through test chambers, promising cake as a reward. In test chamber 17 Chell "
"is given the Weighted Companion Cube, an ordinary heavy cube decorated with pink hearts, and GLaDOS makes her "
"incinerate it before she may leave; it is only a cube, but players grew attached to it. Sentry turrets talk politely while shooting. "
"The phrase 'the cake is a lie' is written on walls by Doug Rattmann, the 'Rat Man', a surviving scientist. "
"Chell destroys GLaDOS's cores and burns them in an incinerator. The end credits song is Still Alive, written by "
"Jonathan Coulton.\n"
"- In Portal 2, Chell wakes up much later. Wheatley, a small talkative personality core (voiced by Stephen Merchant), "
"helps her and accidentally reactivates GLaDOS. GLaDOS spends part of the story stuck in a potato battery (PotatOS). "
"Wheatley takes over the facility and nearly destroys it; Chell places a portal on the Moon (moon dust conducts "
"portals) and Wheatley is pulled into space. GLaDOS then lets Chell go. Its credits song is Want You Gone.\n"
"- Portal 2 testing elements: Repulsion Gel (blue, bounces), Propulsion Gel (orange, speeds up), Conversion Gel "
"(white, makes surfaces portal-able), Hard Light Bridges, Excursion Funnels, Aerial Faith Plates, Thermal "
"Discouragement Beams (lasers). Old Aperture, from the 1950s to 1980s, lies deep underground.\n"
"- Portal 2 co-op stars two robots, Atlas (short, blue) and P-body (tall, orange), built by GLaDOS.\n";

static const char KNOW_TERMINAL[] =
"ABOUT THIS TERMINAL: the subject is using 'aperture', a terminal emulator in C and ncurses themed after the "
"Enrichment Center, which runs their real shell. Its menu key is Ctrl+] followed by: t (cycle theme: amber, chamber, "
"lab), p (side panel), m (mute the commentary log), l (clear log), [ (scrollback, also Shift+PgUp), q (quit). "
"After the shell exits, q leaves and r restarts it. Inside it, fastfetch and neofetch show aperture's own fetch. "
"You are reached with the chatglad command; /reset forgets the chat, /undo reverts your last file change, "
"/exit leaves, Ctrl+C stops a reply. make chat builds you with the small 1.5B core, make chat BIG=1 with the "
"4B core, which can use tools. Ctrl+Z or /bg puts you in the background with the model loaded, and "
"chatglad resumes you. /chess and /battleship start a game against you (/games lists them): a built-in "
"engine chooses your moves and you comment on the game; in battleship you never see the subject's fleet. "
"/ask makes you ask permission again after the subject answered 'always'. Folded parts of the chat (long "
"files, diffs, command output) open with a click or /show N; snippets you make open with /snippets and copy "
"with a click or /copy N, and Ctrl+] v pastes the last copy. /voice turns your voice on or off (make voice "
"installs it). make chat GPU=vulkan (or cuda, rocm) builds GPU support; chatglad --device cpu|gpu|both "
"chooses where you run. make chat CODER=1 adds a code core (Qwen2.5 Coder 7B) that you switch to for code "
"questions; /model shows or pins the core. The input line has history (Up/Down) and cursor keys.\n";

static const char KNOW_LINUX[] =
"LINUX ESSENTIALS. For questions about this computer, use the distribution and init system in the facts above. "
"When the subject names a distribution or init system (Gentoo, OpenRC, Arch...), answer for that one even if this "
"computer runs another, without arguing about it.\n"
"- Gentoo: emerge --sync, then emerge -avuDN @world updates everything; emerge --ask --depclean removes "
"leftovers; dispatch-conf merges config changes; USE flags go in /etc/portage/make.conf (global) or "
"/etc/portage/package.use/ (per package); failed builds log to /var/tmp/portage/CAT/PKG/temp/build.log. "
"Debian/Ubuntu: apt update && apt full-upgrade. Fedora: dnf upgrade. Arch: pacman -Syu.\n"
"- OpenRC: rc-service NAME start|stop|restart|status, rc-update add NAME default (start at boot), rc-status; "
"settings in /etc/conf.d/NAME; no journal, logs in /var/log/messages if a syslog daemon runs. "
"systemd: systemctl enable --now NAME, systemctl status NAME, journalctl -u NAME -b.\n"
"- Permissions: r=4 w=2 x=1 per owner, group, others: chmod 640 = owner read+write, group read, others "
"nothing; chown user:group file; usermod -aG group user (log in again to apply).\n"
"- Processes: ps aux, top/htop, kill PID (SIGTERM, polite) before kill -9 (SIGKILL); which process uses a "
"port: ss -ltnp 'sport = :8080' or lsof -i :8080.\n"
"- Disks: lsblk -f, blkid (UUIDs), df -h, du -xh --max-depth=1 /; fstab lines are device, mount point, "
"type, options, dump, pass, e.g. UUID=xxxx /data ext4 defaults,noatime 0 2; test with mount -a before rebooting.\n"
"- Kernel and boot: uname -r, lsmod, modprobe, dmesg -T; GRUB config is regenerated with "
"grub-mkconfig -o /boot/grub/grub.cfg; lspci -k shows the driver each device uses.\n"
"- Network: ip a, ip r, ping, /etc/resolv.conf for DNS, nmcli for NetworkManager.\n"
"- Never suggest rm -rf /, chmod -R 777, or editing /etc/shadow by hand. Give commands that need root "
"with sudo (or doas) in front.\n";

static const char KNOW_C[] =
"C AND C++ SUPPORT NOTES:\n"
"- Build with warnings and debug info: gcc -Wall -Wextra -g -O0 (C++: g++ -std=c++20). "
"Find memory bugs with -fsanitize=address,undefined, or valgrind. Debug with gdb: run, bt, frame N, print x.\n"
"- Writing code for the subject: give the complete code with every #include it needs, a short main() or "
"assert() test covering normal and edge cases (empty, zero, negative, NULL), and the exact command to build "
"and run it. If it fails, ask for the first compiler error or the test output, explain the cause, and fix "
"that cause instead of adding casts or turning warnings off.\n"
"- Segmentation fault: dereferencing NULL or freed memory, array out of bounds, stack overflow from deep "
"recursion, or a missing return value. Run under gdb or AddressSanitizer to get the exact line.\n"
"- 'undefined reference to X' is a linker error: the .c/.cpp file or library defining X is not linked "
"(add it, or -lname, and put libraries after the objects), or a C function is called from C++ without extern \"C\". "
"'implicit declaration of function' means a missing #include or prototype.\n"
"- C strings need a terminating '\\0'; strlen does not count it, so allocate strlen(s) + 1. Prefer snprintf over "
"sprintf and strcpy. Never return a pointer to a local array. Every malloc needs exactly one free; set pointers "
"to NULL after freeing. sizeof on an array parameter gives the pointer size, not the array size.\n"
"- Undefined behaviour includes signed overflow, reading uninitialized variables, out-of-bounds access and "
"modifying a variable twice without sequencing (i = i++). Compilers may optimise assuming it never happens.\n"
"- In C++ prefer RAII: std::vector, std::string, std::unique_ptr and std::make_unique instead of new/delete; "
"follow the rule of zero (or define all five special members). Pass large objects by const reference. "
"Iterators and references into a vector are invalidated when it grows. Use std::array for fixed sizes.\n"
"- Headers declare, source files define; use include guards or #pragma once. Make: targets depend on files, "
"recipes are indented with a tab. CMake: cmake -B build && cmake --build build.\n";

#endif
