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
"chatglad resumes you.\n";

static const char KNOW_C[] =
"C AND C++ SUPPORT NOTES:\n"
"- Build with warnings and debug info: gcc -Wall -Wextra -g -O0 (C++: g++ -std=c++20). "
"Find memory bugs with -fsanitize=address,undefined, or valgrind. Debug with gdb: run, bt, frame N, print x.\n"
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
