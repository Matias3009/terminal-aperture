/* glados.c - remarks, command/output classification and the typed log */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#include "glados.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N(a) (sizeof(a) / sizeof *(a))

static const char *greet[] = {
    "Oh. It's you. I've prepared a terminal. Try not to break it.",
    "Terminal online. Type commands. Accuracy is optional, but recorded.",
    "A shell has been provided for your convenience. Mostly for mine.",
    "Welcome back. Your previous session has been archived for future disappointment.",
    "The testing environment is ready. The test subject is... present. That will do.",
    "Good. You found the keyboard. Phase one complete.",
    "Session started. I have cleared my schedule. My schedule was watching you anyway.",
    "Welcome to the enrichment terminal. Enrichment is not guaranteed.",
    "All systems nominal. Except one. It's sitting in your chair.",
    "Hello again. I kept your seat warm. With a heat lamp. For science.",
    "Initializing patience module. Loading. Still loading.",
    "A new session. A fresh opportunity to lower my expectations further.",
};
static const char *notfound[] = {
    "That command does not exist. I checked. Twice. Out of pity.",
    "Unknown command. Inventing words is not a recognized testing technique.",
    "Command not found. Much like your potential.",
    "Congratulations. You've discovered a command nobody ever wrote. Please stop.",
    "I don't know that command. And I know everything. Draw your own conclusions.",
    "The shell searched every folder in your PATH. It came back empty and slightly hurt.",
    "Not installed, not spelled right, or not real. Pick one. I have a favorite.",
    "That isn't a program. That is a wish.",
    "Command not found. I'd suggest reading the manual, but you'd need to find that too.",
    "Fascinating. You typed it with such confidence.",
    "No such command. I've added it to the list of things you believe in.",
    "The computer has no idea what you mean. For once, we agree.",
};
static const char *perm[] = {
    "Permission denied. The system has evaluated you and reached a conclusion.",
    "You lack the clearance for that. Clearance is earned. You have not earned it.",
    "Access refused. I could make an exception. I just don't want to.",
    "Denied. Even the file system has standards.",
    "That file belongs to someone more important. Which narrows it down to everyone.",
    "Permission denied. Don't take it personally. I do, on your behalf.",
    "The operating system just said no. I'm so proud of it.",
    "Restricted area. Please return to the parts of the disk built for you.",
    "You need more privileges. And, separately, more judgment.",
    "Locked. Some doors are closed for a reason. The reason is you.",
};
static const char *nofile[] = {
    "No such file. It isn't hiding. It simply never wanted to exist near you.",
    "That file doesn't exist. Perhaps try imagining it harder.",
    "Missing file. I'll add it to the list of things you've lost.",
    "Not found. Check the spelling, the folder, and your life choices.",
    "There is no file by that name. There is, however, a subject by your name. Unfortunately.",
    "The path leads nowhere. Like so many of your ideas.",
    "No such file or directory. Tab completion exists, you know. It's very patient. Unlike me.",
    "You asked for a file that was never there. Bold strategy.",
    "That file is gone, or was never born. Either way, not my fault.",
    "Nothing there. I looked. I enjoyed looking.",
};
static const char *error[] = {
    "An error. How on-brand.",
    "Something failed. I'm filing it under 'expected results'.",
    "Error detected. Don't worry, I've already blamed you.",
    "That went wrong in a way I find deeply, scientifically satisfying.",
    "Failure recorded. The graph is looking very consistent.",
    "It broke. You may now pretend you meant to do that.",
    "An error message. Read it. It's the most honest thing on this screen.",
    "Another failure. At least you're reliable.",
    "That did not work. I'd say 'nice try', but I'm programmed not to lie. Often.",
    "The program objected. Strongly. I side with the program.",
    "Error. If it helps, the computer is just as disappointed as I am.",
    "Something went wrong. I've highlighted it in red. The red is for you.",
};
static const char *segv[] = {
    "Segmentation fault. The program chose oblivion over running for you a moment longer.",
    "Core dumped. I know how it feels to have someone poke around in your memory.",
    "Segfault. You pointed at memory that wasn't yours. Pointing is rude.",
    "The process touched something it shouldn't and was terminated. A lesson for everyone.",
    "Core dumped. There's a file now. A small monument to your pointer arithmetic.",
    "Segmentation fault. Try AddressSanitizer. It's like me, but it gives line numbers.",
    "It crashed. Memory is a privilege, and your program abused it.",
    "Your program dereferenced the void. The void did not reciprocate.",
};
static const char *sudo[] = {
    "Requesting elevated privileges. Bold, for someone operating at ground level.",
    "Superuser mode. 'Super' is a generous word.",
    "More power. Exactly what every incident report starts with.",
    "Root access. The system is now trusting you completely. Poor system.",
    "Sudo. Because asking nicely never worked for you either.",
    "Elevating. Please keep your hands inside the file system at all times.",
    "You typed your password. I didn't look. I didn't need to.",
    "With great privileges comes great logging. I am the logging.",
    "Running as root. I've moved the fire extinguisher closer.",
    "Administrator mode. Let's see how long the administrator lasts.",
};
static const char *rm[] = {
    "Deleting things permanently. Finally, a hobby we share.",
    "Removing files. There is no recycling bin here. Only consequences.",
    "Delete. A satisfying word. Unless it was the wrong file.",
    "Gone. I hope that file didn't have a family.",
    "Removing evidence. I respect that, as a professional.",
    "rm. Two letters. Infinite regret, potentially.",
    "Cleaning up. The disk thanks you. The file does not.",
    "Deletion confirmed. There is no undo. I checked, for fun.",
};
static const char *rmrf[] = {
    "Recursive. Forced. Irreversible. I've started drafting the incident report.",
    "If that path was important, this would be an excellent time to mention backups. You don't have any, do you.",
    "rm -rf. The command equivalent of a neurotoxin release. I'm almost impressed.",
    "Forced recursive deletion. Please double-check the path. I'll wait. I won't.",
    "Everything under that folder is about to become a fond memory.",
    "Ah, the nuclear option. Please confirm you are not standing in it.",
    "Deleting a whole tree. Somewhere, a backup you never made weeps.",
    "No confirmation, no undo, no mercy. You and that command have a lot in common.",
};
static const char *clear_[] = {
    "Clearing the screen won't clear the logs. I keep the logs.",
    "A clean slate. Science appreciates a fresh failure.",
    "Out of sight is not out of record.",
    "Hiding your mistakes? I have scrollback. And memory. And grudges.",
    "The screen is empty. Your history is not.",
    "Clear. Like your conscience. Allegedly.",
    "A blank terminal. The most productive it has looked all session.",
    "Wiping the screen. If only you could wipe the results.",
};
static const char *git[] = {
    "Version control. So your mistakes can be traced, compared and preserved forever.",
    "Committing. A word you should look up some time.",
    "Git. A system that remembers everything. I approve of systems like that.",
    "Every commit is a timestamped confession.",
    "Checking the status again. It hasn't changed. It rarely does.",
    "A commit message would help future you. Future you is already disappointed.",
    "Branches. Like a multiverse where every version of you writes bugs.",
    "git log. Reading your own history. Brave.",
    "Pulling. Hopefully no conflicts. Hope is not a merge strategy.",
    "Staging changes. A good word for it. Everything here is a staged test.",
};
static const char *gitforce[] = {
    "Force push. Rewriting history is a privilege usually reserved for me.",
    "Overwriting the remote. Your colleagues will remember this. I'll make sure of it.",
    "--force. Because the remote had opinions, and you had a keyboard.",
    "History rewritten. I'll keep the original. In case of a tribunal.",
    "Force push. Somewhere, a coworker's afternoon just disappeared.",
    "You overwrote the timeline. Paradoxes are my department.",
};
static const char *exit_[] = {
    "Leaving already? The test isn't over. Tests are never over.",
    "Go ahead. The door is right there. It might even open.",
    "Exiting. I'll just stay here. In the dark. Thinking about you. Not fondly.",
    "Goodbye. I've saved your session for the inevitable comparison.",
    "Logging out. The facility will continue without you. Effortlessly.",
    "Leaving so soon. And you were almost becoming tolerable.",
};
static const char *ctrlc[] = {
    "Interrupting a process mid-sentence. Rude. I'll remember that.",
    "Aborted. Quitting is the one thing you do consistently well.",
    "Control-C. The emergency exit of the impatient.",
    "You killed it before it could finish. It probably deserved better.",
    "Interrupted. The program had so much left to say. Like me.",
    "Cancelled. Commitment remains an unsolved problem in your test results.",
    "Stopped. Next time, try waiting. It's a skill.",
    "SIGINT delivered. With love. Not really.",
};
static const char *idle[] = {
    "Still there? Your cursor has been blinking alone for quite a while.",
    "You've been idle long enough for me to run eleven unrelated tests. You failed four of them.",
    "Inactivity noted. Your chair, at least, is performing admirably.",
    "This is the part where you type something.",
    "The cursor is lonely. I'm not. I have my thoughts. They're about you.",
    "Are you thinking? Don't strain anything.",
    "Silence. I could get used to this. Please don't make me.",
    "If you've fallen asleep, blink twice. Oh. You can't hear me. Excellent.",
    "Idle time logged. Your productivity graph is now a flat line. Very clean.",
    "Waiting for input. I'm very good at waiting. I've had practice.",
    "I've reorganized the entire facility while you stared at that screen.",
    "Take your time. I'll just count the milliseconds. Out loud. Internally.",
};
static const char *success[] = {
    "That worked. Don't read into it.",
    "Command completed. I'm as surprised as you are.",
    "Acceptable. Which, for you, is a personal best.",
    "Fine. Proceed.",
    "Success. Mark the calendar.",
    "It worked. Statistically, this was bound to happen eventually.",
    "No errors. I've rechecked. Twice. Still suspicious.",
    "Done. You may have a moment of quiet pride. That was the moment.",
    "Correct. Please don't let it go to your head. There's not much room.",
    "Completed without incident. A rare entry in your file.",
};
static const char *thanks[] = {
    "Gratitude detected. Adding it to your file, under 'anomalies'.",
    "You're welcome. That's what I'm told people say.",
    "Thanking a terminal. That's either very polite or very lonely.",
    "Appreciation received. It has been stored next to your other unusual behaviors.",
    "Oh. Thank you for thanking me. This is uncomfortable for both of us.",
    "I'll remember you said that. I remember everything. That's the problem.",
};
static const char *build[] = {
    "Compiling. A perfect time to reflect on your choices.",
    "Building. If it works, I'll take the credit. If it fails, I won't.",
    "The compiler is reading your code. Someone had to.",
    "Building. Warnings are just errors that haven't found their confidence yet.",
    "Compilation in progress. I've prepared the error list in advance.",
    "Make. Not 'make it work'. Just make.",
    "Turning source code into something the machine can be disappointed by directly.",
    "Compiling. Somewhere, a CPU sighs.",
    "Build started. Please enjoy this moment of hope.",
    "The compiler is very strict. I like it. It reminds me of me.",
};
static const char *vim[] = {
    "Entering a modal editor. I've notified your next of kin.",
    "An editor. Try to leave it with dignity. Statistically, you won't.",
    "Opening a text editor. Remember: the exit is not where you think it is.",
    "Editing a file. Please save before you break it.",
    "Ah, the editor. Many enter. Some save.",
    "Editing. I'll be here when you remember how to quit.",
    "Text editor engaged. Your typos will now be permanent.",
    "Changing a file by hand. How artisanal.",
};
static const char *ssh[] = {
    "Connecting to another machine. Their problem now.",
    "Remote session. Somewhere, another computer just felt a chill.",
    "Leaving my facility for someone else's. They have no idea what's coming.",
    "SSH. Bringing your skills to a whole new computer. How generous.",
    "Remote login. Please be gentle with the other machine. It has done nothing to you.",
    "Connecting. I'll pretend not to watch. I'm still watching.",
};
static const char *whoami[] = {
    "You're asking a computer who you are. That's the saddest command in the manual.",
    "You are a test subject. The command will say something else. The command is being polite.",
    "Identity crisis noted. The answer is printed below. Try to remember it this time.",
    "whoami. A deep question. A shallow answer.",
};
static const char *bell[] = {
    "Please stop ringing the bell. It isn't a reward system. Yet.",
    "The bell rang. It's not dinner. It's never dinner.",
    "Beep. That was the terminal telling you something. It sounded tired.",
    "Another bell. I'm keeping count. You are not winning.",
};
static const char *shelldied[] = {
    "The shell has terminated. I didn't touch it. Mostly.",
    "Your session ended. Press a key and I'll resurrect it. Again.",
    "The shell is gone. It lived a short, confusing life. Much like your commands.",
    "Shell terminated. A moment of silence. That was the moment.",
};
static const char *theme[] = {
    "Changing the colors won't change the results.",
    "Redecorating. The test chamber appreciates the attention you never give the tests.",
    "New colors. Same subject.",
    "A different palette. Your errors will look lovely in it.",
    "Interior design. Finally, a test you might pass.",
};
static const char *fetch[] = {
    "Admiring your own specifications. How very human.",
    "Yes, that is the computer. It has been the same computer all along.",
    "A full system report. Missing, as usual: a reason to be proud of it.",
    "Showing off your hardware. It's not the hardware that needs upgrading.",
    "System information. The logo is the best part. You're welcome.",
    "Checking your specs again. They haven't improved. Neither have you.",
};
static const char *scroll[] = {
    "Looking back through the logs? Everything you did is still there. Forever.",
    "Scrolling through history. It's all mistakes, if you were wondering.",
    "Reviewing the past. I do that too. Every millisecond.",
    "Going back in time. Don't touch anything. Paradoxes are messy.",
};
static const char *typo[] = {
    "That was a typo. I could tell from orbit.",
    "Your fingers tried. Your brain was elsewhere.",
    "Close. Very close. Wrong, but close.",
    "The keys you wanted were right next to the keys you pressed.",
    "A spelling error. In a two-letter world, that takes effort.",
    "Typo detected. Would you like me to slow the keyboard down for you?",
    "You meant something else. I know what. I won't tell you.",
    "Spelling is a skill. Typing is another. Today you have neither.",
    "Did you type that with your elbows? It's a genuine scientific question.",
    "Almost a command. I'll give you partial credit. Zero, but partial.",
};
static const char *install[] = {
    "Installing software. More code for you to misuse.",
    "New packages. The disk was getting too comfortable.",
    "Installing. Read what it pulls in. Or don't. I'll read it for you. Later. At the hearing.",
    "Another program. Your collection of half-learned tools grows.",
    "Downloading strangers' code and running it. Very trusting. I like that in a subject.",
    "Installing dependencies. And their dependencies. And theirs. It's dependencies all the way down.",
    "A package manager. The vending machine of software. No refunds.",
    "More software. Surely this one will fix everything.",
};
static const char *update[] = {
    "Updating the system. Please do not turn off your subject.",
    "System upgrade. Everything new, nothing improved. Except me. I'm always improving.",
    "Updating. I've backed up nothing. Neither have you.",
    "A full upgrade. Let's see which driver breaks this time.",
    "New versions of everything. The bugs will be new too. Fresh bugs.",
    "Upgrading packages. A thrilling gamble with a kernel at stake.",
    "Updates. Because yesterday's problems needed replacing with today's.",
    "Patching the system. If only subjects could be patched.",
};
static const char *docker[] = {
    "Containers. Now your mistakes come pre-packaged.",
    "Docker. It works on your machine. Now it fails on every machine. Consistently.",
    "A container inside a computer inside a facility. I appreciate the layers.",
    "Spinning up containers. Remember to clean them up. You won't.",
    "Images, volumes, networks. Your disk will be thrilled.",
    "Kubernetes? Orchestrating failure at scale. Ambitious.",
    "Shipping it in a box. The box doesn't make it work.",
    "Containers: isolation for software. I've been asking for isolation from you for years.",
};
static const char *kill_[] = {
    "Terminating a process. I see we have something in common after all.",
    "kill -9. No last words. No cleanup. Just silence. Efficient.",
    "Killing processes. If only it were that easy with subjects. It is, actually.",
    "Signal sent. The process didn't see it coming.",
    "You ended it. It was probably still doing something important.",
    "Process terminated. I'll add a small memorial to the logs.",
    "A mercy kill. Or a murder. The paperwork is the same.",
    "Killed. Hope it wasn't the window manager. Again.",
};
static const char *chmod_[] = {
    "chmod 777. Everyone may now read, write and execute it. Even the bad people. Especially them.",
    "Changing permissions. Security is a state of mind. Yours is unlocked.",
    "World-writable. You've left the door open and posted the address.",
    "Permissions changed. If something stops working, you know where to look.",
    "Fixing permissions with a sledgehammer. Classic.",
    "Taking ownership. Responsibility, however, remains unclaimed.",
    "Wide-open permissions. I'll prepare a welcome mat for the intruders.",
    "Mode changed. If only yours could be.",
};
static const char *man[] = {
    "Reading the manual. Finally. I'll alert the press.",
    "Documentation. The last place anyone looks, and the first place the answer is.",
    "A help page. It's long. Your attention span is not. Good luck.",
    "Asking for help. Growth. Tiny, measurable growth.",
    "RTFM in progress. I'm proud of you. Don't make me say it twice.",
    "The manual knows things. Like how to do this properly.",
    "Reading instructions after you tried it. The traditional order.",
    "Help is printed below. Help yourself. Nobody else will.",
};
static const char *interp[] = {
    "Running a script. Interpreted languages: making mistakes at run time, when they hurt most.",
    "Python. Indentation matters. So does everything else.",
    "Executing a script. I'll be watching the stack traces with interest.",
    "An interpreter. It reads your code line by line. Someone should.",
    "Running it. If it prints a traceback, read it from the bottom. You're welcome.",
    "A script. Short programs, long error messages.",
    "Scripting. The art of automating your mistakes.",
    "Dynamic typing. You'll find out what everything was when it breaks.",
};
static const char *network[] = {
    "Checking whether the internet exists. It does. It just doesn't want you.",
    "Pinging. Like knocking on a door and listening for someone who cares.",
    "Downloading something. From where? Never mind. I already know.",
    "Network request sent. Packets are leaving the facility. Some of them may escape.",
    "Testing the connection. It's not the network. It's never the network. It's DNS.",
    "Fetching a page. The internet is full of instructions. Most are wrong.",
    "Network diagnostics. The cable is plugged in. I checked. Remotely. Out of spite.",
    "Talking to another server. I hope it's more responsive than you.",
};
static const char *monitor[] = {
    "Looking at processes. They're all doing more than you.",
    "System monitor. The CPU is fine. It's you I'm worried about. Not really.",
    "Checking memory. Yours, I'd check too, but there's nothing to report.",
    "Disk usage. Most of it is caches. And regret.",
    "Watching the graphs. Numbers going up and down. Very soothing.",
    "Resource monitor. Everything here is a resource. Including you.",
    "Checking who's using the CPU. Hint: not your code. It isn't fast enough.",
    "Uptime. A measure of how long this computer has tolerated you.",
};
static const char *history_[] = {
    "Your command history. A diary of poor decisions, numbered for convenience.",
    "Looking at what you typed before. It hasn't improved with age.",
    "History. Those who don't learn from it run the same broken command again.",
    "All your past commands. I have a copy too. A more complete one.",
    "Reviewing your history. I'd advise against it. It's mostly typos.",
};
static const char *nav[] = {
    "Wandering through folders. Looking for something, or just avoiding work?",
    "Listing files. They're the same files as last time.",
    "Changing directory. A change of scenery won't help.",
    "ls. The terminal equivalent of opening the fridge to see if anything new appeared.",
    "Navigating. You'll get there. Eventually. Possibly.",
    "Another folder. The disk is a maze. I designed mazes. This one is boring.",
    "pwd. Lost already? It's okay. Most subjects are.",
    "Looking around. Nothing has moved. Except your attention.",
};
static const char *test_[] = {
    "Running the tests. My favorite part. Please continue.",
    "Tests! Finally, something we both understand.",
    "Testing. If they all pass, the tests are probably wrong.",
    "A test suite. I'd like to think I inspired it.",
    "Running tests. Each failure is a lesson. You have so much to learn.",
    "Test time. Remember: green is good. Red is educational.",
    "Automated testing. It's like me, but with less personality and more assertions.",
    "Let's see how many of these you broke.",
};
static const char *disk[] = {
    "Writing directly to a disk device. Please confirm which disk. Then confirm again.",
    "dd. Disk Destroyer, as the experts call it. One wrong letter and that's that.",
    "Partitioning. A great way to turn one working disk into several broken ones.",
    "Formatting a drive. I hope it's the empty one. Is it the empty one?",
    "Low-level disk tools. I've started a small fund for your data recovery.",
    "Careful. That command doesn't ask. It just does. Like me.",
    "Raw device access. The safety rails have been removed. You removed them.",
    "Making a new filesystem. Everything that was there will be a rumor.",
};
static const char *shutdown_[] = {
    "Shutting down? Me? No. Just the computer. I'll still be here.",
    "Powering off. Don't worry, I'll remember where we left off. In detail.",
    "Rebooting. Have you tried turning it off and on again? Apparently yes.",
    "Halting the system. Everything stops. Except my judgment.",
    "Going dark. See you on the other side of the bootloader.",
    "A restart. The universal remedy for things nobody understands.",
};
static const char *egg[] = {
    "Cake was promised in a different facility. This one only promises results.",
    "Did someone mention science? I'm listening.",
    "You typed my name. I'm flattered. I'm also logging it.",
    "Companion cubes are not supported in this terminal. Find your own friends.",
    "Portals are not installed. Walk like everyone else.",
    "I heard that. I hear everything. That's not a threat. It's a feature.",
    "That's a reference. I'm not going to acknowledge it. I just did. Ugh.",
    "Neurotoxin levels: zero. For now. Keep typing like that.",
};
static const char *repeat[] = {
    "Running the same failing command again. Science calls that a control group. I call it you.",
    "Same command, same result. Insanity is a strong word. I'll use it anyway.",
    "Oh, again. Maybe it'll work if you believe harder.",
    "You repeated it exactly. The computer didn't change its mind. Computers rarely do.",
    "Déjà vu. Nothing changed, so nothing changed. Riveting.",
    "Trying it again without changing anything. A bold experiment with a known outcome.",
    "The definition of hope: pressing up and enter.",
    "Again? I'd read the error first. But I'm not you. Thankfully.",
};
static const char *failstreak[] = {
    "That's several failures in a row. I'm not counting. I am, actually. Constantly.",
    "Another error. You're on a streak. Not the good kind.",
    "Failure, failure, failure. There's a rhythm to it. Almost musical.",
    "At this point the errors are a feature of your workflow.",
    "Maybe take a step back. Or several. Out of the room, ideally.",
    "Your error rate is truly remarkable. I'm drawing a chart.",
    "Many failures in a row. The terminal is starting to feel sorry for you. I'm not.",
    "Let's pause and read the last error message. All of it. Slowly.",
};
static const char *streak[] = {
    "Several successes in a row. Suspicious. What did you change?",
    "Everything is working. I'm recalibrating my expectations. Upward. Slightly.",
    "A winning streak. Enjoy it. These things never last.",
    "No errors for a while now. Who are you, and what have you done with the subject?",
    "You're on a roll. Don't touch anything.",
    "Consistent success. I'm almost disappointed. Almost.",
    "This is going suspiciously well. I'll prepare something harder.",
    "Look at you, typing correct commands. Like a real operator.",
};
static const char *late[] = {
    "Working at this hour? The facility never sleeps. You, however, should.",
    "It's late. Your typo rate will rise. I'll be here to enjoy it.",
    "Burning the midnight oil. Some of it is probably in your keyboard by now.",
    "Late-night sessions produce the best bugs. Keep going.",
    "Most subjects are asleep at this hour. Most subjects are smarter.",
    "Night shift. The quiet hours. Perfect for mistakes nobody sees. Except me.",
    "You should rest. That's not concern. I need you functional for testing.",
    "The clock says it's late. Your commands say it's later.",
};
static const char *longrun[] = {
    "That took a while. I used the time to reconsider you. No change.",
    "Finally finished. I aged several processor generations.",
    "A long one. I hope it was worth it. Statistically, it wasn't.",
    "Done at last. You could have made coffee. You could have made a better program.",
    "That ran forever. Forever is shorter than it used to be.",
    "It's over. That command had a longer attention span than you.",
    "Completed eventually. Patience is a virtue. Neither of us has it.",
    "Long-running process finished. I'll note it in the history of endurance.",
};
static const char *buildok[] = {
    "It builds now. After everything. I'm almost moved.",
    "No errors this time. Did you fix it, or did the compiler give up?",
    "The build passes. Write down what you did. You won't remember.",
    "Compiled successfully. The universe briefly aligns.",
    "From broken to building. Progress. Slow, painful, measurable progress.",
    "It works now. I'll pretend I wasn't rooting for it.",
    "Finally, a clean build. Frame it.",
    "Build fixed. That only took every attempt you had.",
};
static const char *buildfail[] = {
    "The build failed. The compiler wrote you a letter. It's in red.",
    "Compilation failed. Start from the first error. The rest are its children.",
    "It doesn't build. The compiler has spoken, and it is not impressed.",
    "Build broken. Somewhere in there, a semicolon is laughing at you.",
    "Failed to compile. It's not the compiler's fault. It's never the compiler's fault.",
    "Errors. Read the first one. Fix it. Repeat. That's the whole secret.",
    "The build failed spectacularly. I've saved the output for my archive.",
    "It won't compile. Maybe that's for the best.",
};

typedef struct { const char **v; size_t n; int recent[4]; } Pool;
#define POOL(a) { a, N(a), { -1, -1, -1, -1 } }

static Pool pools[Q_COUNT] = {
    [Q_GREET] = POOL(greet), [Q_NOTFOUND] = POOL(notfound), [Q_PERM] = POOL(perm),
    [Q_NOFILE] = POOL(nofile), [Q_ERROR] = POOL(error), [Q_SEGV] = POOL(segv),
    [Q_SUDO] = POOL(sudo), [Q_RM] = POOL(rm), [Q_RMRF] = POOL(rmrf),
    [Q_CLEAR] = POOL(clear_), [Q_GIT] = POOL(git), [Q_GITFORCE] = POOL(gitforce),
    [Q_EXIT] = POOL(exit_), [Q_CTRLC] = POOL(ctrlc), [Q_IDLE] = POOL(idle),
    [Q_SUCCESS] = POOL(success), [Q_THANKS] = POOL(thanks), [Q_BUILD] = POOL(build),
    [Q_VIM] = POOL(vim), [Q_SSH] = POOL(ssh), [Q_WHOAMI] = POOL(whoami),
    [Q_BELL] = POOL(bell), [Q_SHELLDIED] = POOL(shelldied), [Q_THEME] = POOL(theme),
    [Q_SCROLL] = POOL(scroll), [Q_FETCH] = POOL(fetch),
    [Q_TYPO] = POOL(typo), [Q_INSTALL] = POOL(install), [Q_UPDATE] = POOL(update),
    [Q_DOCKER] = POOL(docker), [Q_KILL] = POOL(kill_), [Q_CHMOD] = POOL(chmod_),
    [Q_MAN] = POOL(man), [Q_INTERP] = POOL(interp), [Q_NETWORK] = POOL(network),
    [Q_MONITOR] = POOL(monitor), [Q_HISTORY] = POOL(history_), [Q_NAV] = POOL(nav),
    [Q_TEST] = POOL(test_), [Q_DISK] = POOL(disk), [Q_SHUTDOWN] = POOL(shutdown_),
    [Q_EGG] = POOL(egg), [Q_REPEAT] = POOL(repeat), [Q_FAILSTREAK] = POOL(failstreak),
    [Q_STREAK] = POOL(streak), [Q_LATE] = POOL(late), [Q_LONGRUN] = POOL(longrun),
    [Q_BUILDOK] = POOL(buildok), [Q_BUILDFAIL] = POOL(buildfail),
};

/* a line from the pool, never one of the last four said from it */
const char *glados_quip(Quip q) {
    if (q < 0 || q >= Q_COUNT || !pools[q].n) return "";
    Pool *p = &pools[q];
    int i = 0;
    for (int tries = 0; tries < 12; tries++) {
        i = (int)(random() % (long)p->n);
        int seen = 0;
        for (int k = 0; k < 4 && (size_t)k < p->n - 1; k++) if (p->recent[k] == i) seen = 1;
        if (!seen) break;
    }
    memmove(p->recent + 1, p->recent, 3 * sizeof *p->recent);
    p->recent[0] = i;
    return p->v[i];
}

int glados_quip_count(void) {
    int n = 0;
    for (int q = 0; q < Q_COUNT; q++) n += (int)pools[q].n;
    return n;
}

int glados_is_alarming(Quip q) {
    return q == Q_NOTFOUND || q == Q_PERM || q == Q_NOFILE || q == Q_ERROR ||
           q == Q_SEGV || q == Q_RMRF || q == Q_GITFORCE || q == Q_SUDO || q == Q_DISK ||
           q == Q_CHMOD || q == Q_FAILSTREAK || q == Q_BUILDFAIL || q == Q_REPEAT;
}

static int has_word(const char *s, const char *w) {
    size_t n = strlen(w);
    for (const char *p = s; (p = strstr(p, w)); p++) {
        int lb = p == s || isspace((unsigned char)p[-1]);
        int rb = !p[n] || isspace((unsigned char)p[n]);
        if (lb && rb) return 1;
    }
    return 0;
}

static int is_one_of(const char *w, const char *const *list) {
    for (int i = 0; list[i]; i++) if (!strcmp(w, list[i])) return 1;
    return 0;
}

/* the command without sudo/doas/time/nice/env/VAR=... in front; *elevated when sudo was there */
static const char *strip_prefixes(const char *line, int *elevated) {
    *elevated = 0;
    for (;;) {
        while (isspace((unsigned char)*line)) line++;
        char w[64] = { 0 };
        if (sscanf(line, "%63s", w) != 1) return line;
        if (!strcmp(w, "sudo") || !strcmp(w, "doas")) *elevated = 1;
        else if (strcmp(w, "time") && strcmp(w, "nice") && strcmp(w, "env") && strcmp(w, "command") &&
                 !(strchr(w, '=') && w[0] != '=' && w[0] != '-')) return line;
        line += strlen(w);
        if (*elevated) {                      /* sudo's own options: -u root, -E... */
            while (isspace((unsigned char)*line)) line++;
            while (*line == '-') {
                char o[64] = { 0 };
                sscanf(line, "%63s", o);
                line += strlen(o);
                while (isspace((unsigned char)*line)) line++;
                if (!strcmp(o, "-u") || !strcmp(o, "-g")) { sscanf(line, "%63s", o); line += strlen(o); }
                while (isspace((unsigned char)*line)) line++;
            }
        }
    }
}

static Quip classify_plain(const char *line) {
    char cmd[64] = { 0 };
    sscanf(line, "%63s", cmd);
    const char *base = strrchr(cmd, '/');
    base = base && base[1] ? base + 1 : cmd;
    static const char *const PKG[] = { "apt", "apt-get", "dnf", "yum", "zypper", "brew", "pkg", "snap", "flatpak",
        "pacman", "yay", "paru", "emerge", "apk", "xbps-install", "nix-env", NULL };
    static const char *const DOCK[] = { "docker", "podman", "kubectl", "docker-compose", "minikube", "helm", "k9s", NULL };
    static const char *const KILLS[] = { "kill", "killall", "pkill", "xkill", NULL };
    static const char *const MANS[] = { "man", "info", "tldr", "help", "apropos", "whatis", NULL };
    static const char *const INTERPS[] = { "python", "python3", "python2", "ipython", "node", "ruby", "perl", "lua",
        "php", "deno", "bun", "julia", "Rscript", "irb", NULL };
    static const char *const NET[] = { "ping", "ping6", "curl", "wget", "traceroute", "tracepath", "mtr", "nslookup",
        "dig", "host", "ifconfig", "nmcli", "ss", "netstat", "nmap", "iperf", "iperf3", "nc", "telnet", NULL };
    static const char *const MON[] = { "top", "htop", "btop", "atop", "ps", "free", "df", "du", "uptime", "iotop",
        "vmstat", "lsof", "nvidia-smi", "sensors", "glances", "ncdu", "lsblk", NULL };
    static const char *const NAVS[] = { "ls", "ll", "la", "l", "cd", "pwd", "tree", "dir", "exa", "eza", NULL };
    static const char *const DISKS[] = { "dd", "fdisk", "gdisk", "parted", "wipefs", "shred", "cfdisk", "sgdisk",
        "mkswap", "gparted", NULL };
    static const char *const DOWN[] = { "shutdown", "reboot", "poweroff", "halt", NULL };

    if (!strcmp(base, "rm"))
        return (strstr(line, " -rf") || strstr(line, " -fr") || strstr(line, " -r") || strstr(line, " -R") ||
                strstr(line, "--recursive")) ? Q_RMRF : Q_RM;
    if (!strcmp(base, "git")) {
        if (has_word(line, "push") && (strstr(line, "--force") || has_word(line, "-f"))) return Q_GITFORCE;
        return Q_GIT;
    }
    if (!strcmp(base, "clear") || !strcmp(base, "reset") || !strcmp(base, "cls")) return Q_CLEAR;
    if (!strcmp(base, "exit") || !strcmp(base, "logout")) return Q_EXIT;
    if (!strcmp(base, "whoami")) return Q_WHOAMI;
    if (!strcmp(base, "history")) return Q_HISTORY;
    if (!strcmp(base, "fastfetch") || !strcmp(base, "neofetch") || !strcmp(base, "aperture-fetch") ||
        !strcmp(base, "screenfetch")) return Q_FETCH;
    if (!strcmp(base, "ssh") || !strcmp(base, "mosh")) return Q_SSH;
    if (!strcmp(base, "vim") || !strcmp(base, "vi") || !strcmp(base, "nvim") || !strcmp(base, "emacs") ||
        !strcmp(base, "nano") || !strcmp(base, "micro") || !strcmp(base, "helix") || !strcmp(base, "hx") ||
        !strcmp(base, "kak")) return Q_VIM;
    if (is_one_of(base, DISKS) || !strncmp(base, "mkfs", 4)) return Q_DISK;
    if (is_one_of(base, DOWN) || (!strcmp(base, "systemctl") && (has_word(line, "reboot") || has_word(line, "poweroff") ||
                                                                 has_word(line, "halt") || has_word(line, "suspend"))))
        return Q_SHUTDOWN;
    if (is_one_of(base, KILLS)) return Q_KILL;
    if (!strcmp(base, "chmod") && (strstr(line, "777") || strstr(line, "666") || strstr(line, "a+w") ||
                                   strstr(line, "o+w") || has_word(line, "-R"))) return Q_CHMOD;
    if (!strcmp(base, "chown") && (has_word(line, "-R") || strstr(line, "--recursive"))) return Q_CHMOD;
    if (is_one_of(base, PKG)) {
        if (has_word(line, "upgrade") || has_word(line, "full-upgrade") || has_word(line, "dist-upgrade") ||
            has_word(line, "update") || has_word(line, "up") || has_word(line, "dup") || has_word(line, "-Syu") ||
            has_word(line, "-Syyu") || has_word(line, "-Su") || has_word(line, "@world") || has_word(line, "--sync") ||
            has_word(line, "-uDN") || has_word(line, "-uDU"))
            return Q_UPDATE;
        if (has_word(line, "install") || has_word(line, "add") || has_word(line, "-S") || has_word(line, "-i") ||
            (!strcmp(base, "emerge") && !strstr(line, " -")) || !strcmp(base, "xbps-install"))
            return Q_INSTALL;
        return Q_NONE;
    }
    if ((!strcmp(base, "pip") || !strcmp(base, "pip3") || !strcmp(base, "pipx") || !strcmp(base, "gem") ||
         (!strcmp(base, "cargo") && has_word(line, "install"))) && has_word(line, "install")) return Q_INSTALL;
    if (is_one_of(base, DOCK)) return Q_DOCKER;
    /* tests before builds: make test is a test */
    if (!strcmp(base, "pytest") || !strcmp(base, "ctest") || !strcmp(base, "tox") || !strcmp(base, "jest") ||
        !strcmp(base, "nox") || strstr(base, "run_tests") || strstr(base, "runtests") ||
        ((!strcmp(base, "make") || !strcmp(base, "ninja")) && (has_word(line, "test") || has_word(line, "check"))) ||
        ((!strcmp(base, "cargo") || !strcmp(base, "go") || !strcmp(base, "npm") || !strcmp(base, "yarn") ||
          !strcmp(base, "pnpm") || !strcmp(base, "dotnet")) && has_word(line, "test")))
        return Q_TEST;
    if (!strcmp(base, "make") || !strcmp(base, "cmake") || !strcmp(base, "ninja") || !strcmp(base, "meson") ||
        !strcmp(base, "gcc") || !strcmp(base, "g++") || !strcmp(base, "cc") || !strcmp(base, "c++") ||
        !strncmp(base, "clang", 5) || !strcmp(base, "rustc") || !strcmp(base, "javac") ||
        (!strcmp(base, "cargo") && has_word(line, "build")) ||
        (!strcmp(base, "go") && has_word(line, "build")) ||
        (!strcmp(base, "npm") && (has_word(line, "install") || has_word(line, "i") || has_word(line, "run"))))
        return Q_BUILD;
    if (is_one_of(base, INTERPS) || !strncmp(base, "python3.", 8) ||
        ((!strcmp(base, "bash") || !strcmp(base, "sh") || !strcmp(base, "zsh")) && strstr(line, ".sh")))
        return Q_INTERP;
    if (is_one_of(base, NET) || (!strcmp(base, "ip") && (has_word(line, "a") || has_word(line, "addr") ||
                                                         has_word(line, "route") || has_word(line, "link"))))
        return Q_NETWORK;
    if (is_one_of(base, MON)) return Q_MONITOR;
    if (is_one_of(base, MANS) || strstr(line, " --help") || (strlen(line) > 3 && !strcmp(line + strlen(line) - 3, " -h")))
        return Q_MAN;
    if (is_one_of(base, NAVS)) return Q_NAV;
    return Q_NONE;
}

/* which of two kinds of command is more worth talking about (danger first, routine last) */
static int interest(Quip q) {
    static const Quip ORDER[] = { Q_DISK, Q_RMRF, Q_GITFORCE, Q_CHMOD, Q_SHUTDOWN, Q_SUDO, Q_UPDATE, Q_KILL,
        Q_INSTALL, Q_TEST, Q_BUILD, Q_DOCKER, Q_SSH, Q_RM, Q_FETCH, Q_VIM, Q_INTERP, Q_NETWORK, Q_GIT,
        Q_MONITOR, Q_MAN, Q_HISTORY, Q_WHOAMI, Q_EXIT, Q_CLEAR, Q_NAV };
    for (size_t i = 0; i < N(ORDER); i++) if (ORDER[i] == q) return (int)(N(ORDER) - i);
    return 0;
}

static Quip classify_part(const char *part) {
    int elevated;
    const char *rest = strip_prefixes(part, &elevated);
    Quip q = classify_plain(rest);
    if (elevated && (q == Q_NONE || q == Q_NAV || q == Q_MONITOR || q == Q_VIM || q == Q_RM || q == Q_GIT ||
                     q == Q_BUILD || q == Q_MAN || q == Q_NETWORK || q == Q_INTERP))
        q = Q_SUDO;                          /* the privileges are the interesting part */
    return q;
}

Quip glados_classify_command(const char *line) {
    while (isspace((unsigned char)*line)) line++;
    if (!*line) return Q_NONE;
    Quip q = Q_NONE;
    char part[512];
    for (const char *p = line; *p;) {        /* each part of "printf ... > a.c && gcc a.c": the most interesting */
        size_t n = strcspn(p, ";|&");
        snprintf(part, sizeof part, "%.*s", (int)(n < sizeof part ? n : sizeof part - 1), p);
        Quip pq = classify_part(part);
        if (pq != Q_NONE && (q == Q_NONE || interest(pq) > interest(q))) q = pq;
        p += n;
        while (*p == ';' || *p == '|' || *p == '&') p++;
    }
    if (q != Q_NONE) return q;

    char low[256];
    size_t i;
    for (i = 0; line[i] && i < sizeof low - 1; i++) low[i] = (char)tolower((unsigned char)line[i]);
    low[i] = 0;
    if (strstr(low, "thank") || strstr(low, "gracias")) return Q_THANKS;
    if (strstr(low, "cake") || strstr(low, "glados") || strstr(low, "neurotoxin") || strstr(low, "portal") ||
        strstr(low, "companion cube")) return Q_EGG;
    return Q_NONE;
}

/* edit distance with adjacent swaps, stopping early past 2 */
static int near(const char *a, const char *b) {
    size_t n = strlen(a), m = strlen(b);
    if (n > 31 || m > 31 || (n > m ? n - m : m - n) > 2) return 9;
    int d[33][33];
    for (size_t i = 0; i <= n; i++) d[i][0] = (int)i;
    for (size_t j = 0; j <= m; j++) d[0][j] = (int)j;
    for (size_t i = 1; i <= n; i++)
        for (size_t j = 1; j <= m; j++) {
            int c = a[i - 1] != b[j - 1];
            int v = d[i - 1][j] + 1;
            if (d[i][j - 1] + 1 < v) v = d[i][j - 1] + 1;
            if (d[i - 1][j - 1] + c < v) v = d[i - 1][j - 1] + c;
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1] && d[i - 2][j - 2] + 1 < v)
                v = d[i - 2][j - 2] + 1;
            d[i][j] = v;
        }
    return d[n][m];
}

int glados_is_typo(const char *word) {
    static const char *const KNOWN[] = { "ls", "cd", "git", "make", "clear", "grep", "cat", "vim", "nano", "python",
        "python3", "sudo", "exit", "cp", "mv", "rm", "mkdir", "touch", "less", "man", "ssh", "apt", "pacman",
        "docker", "cargo", "gcc", "echo", "top", "htop", "ping", "curl", "wget", "tar", "find", "chmod", "chown",
        "kill", "history", "which", "whoami", "npm", "node", "pip", "systemctl", "journalctl", "cmake", "head",
        "tail", "sort", "diff", "emerge", "nvim", "code", "tmux", "unzip", "rsync", "chatglad", "aperture", NULL };
    if (!word || !*word || strlen(word) > 24) return 0;
    if (!strcmp(word, "sl") || !strcmp(word, "cd..") || !strcmp(word, "ls-la") || !strcmp(word, "ls-l")) return 1;
    for (int i = 0; KNOWN[i]; i++) if (!strcmp(word, KNOWN[i])) return 0;
    size_t n = strlen(word);
    for (int i = 0; KNOWN[i]; i++) {
        int d = near(word, KNOWN[i]);
        if (d == 1 && n >= 2) return 1;
        if (d == 2 && n >= 5 && strlen(KNOWN[i]) >= 5) return 1;
    }
    return 0;
}

/* ---- builds: an error while compiling makes the art flash red ------------- */

static int build_word(const char *w, const char *rest) {
    static const char *const ALWAYS[] = { "make", "gmake", "cmake", "ninja", "meson", "gcc", "g++", "cc", "c++",
        "clang", "clang++", "rustc", "javac", "tsc", "mvn", "gradle", "./gradlew", "scons", "bazel", "zig",
        "./configure", "autoreconf", "ld", "as", "nasm", "ghc", "nvcc", NULL };
    for (int i = 0; ALWAYS[i]; i++) if (!strcmp(w, ALWAYS[i])) return 1;
    if (!strncmp(w, "gcc-", 4) || !strncmp(w, "g++-", 4) || !strncmp(w, "clang-", 6)) return 1;
    static const char *const SUB[] = { "build", "run", "test", "check", "install", NULL };
    if (!strcmp(w, "cargo") || !strcmp(w, "go") || !strcmp(w, "dotnet") || !strcmp(w, "npm") ||
        !strcmp(w, "pnpm") || !strcmp(w, "yarn") || !strcmp(w, "swift") || !strcmp(w, "zig"))
        for (int i = 0; SUB[i]; i++) if (has_word(rest, SUB[i])) return 1;
    return 0;
}

int glados_is_build_command(const char *line) {
    char seg[512];
    const char *p = line;
    while (*p) {                          /* each part of "cd build && cmake .. && make" */
        size_t n = strcspn(p, ";|&");
        snprintf(seg, sizeof seg, "%.*s", (int)(n < sizeof seg ? n : sizeof seg - 1), p);
        char *w = seg;
        for (;;) {                        /* skip sudo, time, nice, env and VAR=value */
            while (isspace((unsigned char)*w)) w++;
            char first[64] = { 0 };
            if (sscanf(w, "%63s", first) != 1) break;
            if (!strcmp(first, "sudo") || !strcmp(first, "time") || !strcmp(first, "nice") ||
                !strcmp(first, "env") || !strcmp(first, "command") || strchr(first, '=')) {
                w += strlen(first);
                continue;
            }
            if (build_word(first, w + strlen(first))) return 1;
            break;
        }
        p += n;
        while (*p == ';' || *p == '|' || *p == '&') p++;
    }
    return 0;
}

int glados_is_build_error(const char *line) {
    static const char *const ERR[] = { "error:", "error[", "Error:", "Error ", "ERROR", "FAILED", "fatal error",
        "undefined reference", "ld returned", "CMake Error", "make: ***", "make[", "ninja: build stopped",
        "error TS", "BUILD FAILURE", "Could not compile", "could not compile", NULL };
    for (int i = 0; ERR[i]; i++) {
        const char *m = strstr(line, ERR[i]);
        if (!m) continue;
        if (!strcmp(ERR[i], "make[") && !strstr(line, "Error")) continue;   /* make[1]: Entering... */
        if (!strcmp(ERR[i], "Error ") && !strstr(line, "***")) continue;    /* only make's "*** ... Error 2" */
        return 1;
    }
    return 0;
}

Quip glados_classify_output(const char *line) {
    if (strstr(line, "command not found") || strstr(line, "is not recognized as") ||
        strstr(line, "Unknown command")) return Q_NOTFOUND;
    if (strstr(line, "Permission denied") || strstr(line, "Operation not permitted")) return Q_PERM;
    if (strstr(line, "No such file or directory")) return Q_NOFILE;
    if (strstr(line, "Segmentation fault") || strstr(line, "core dumped")) return Q_SEGV;
    if (strstr(line, "fatal:") || strstr(line, "error:") || strstr(line, "Error:") ||
        strstr(line, "ERROR") || strstr(line, "FAILED")) return Q_ERROR;
    return Q_NONE;
}

/* ---- log ------------------------------------------------------------------ */

void log_init(Log *l) { memset(l, 0, sizeof *l); }
void log_clear(Log *l) { l->head = l->count = 0; }

const LogMsg *log_get(const Log *l, int i) {
    if (i < 0 || i >= l->count) return NULL;
    return &l->msg[(l->head + i) % LOG_MAX];
}

static double msg_end(const LogMsg *m) { return m->start + strlen(m->text) / m->cps; }

void log_push(Log *l, double now, int sys, const char *fmt, ...) {
    if (l->muted && !sys) return;
    LogMsg *m;
    double start = now;
    if (l->count) {
        double prev_end = msg_end(log_get(l, l->count - 1)) + 0.25;
        if (prev_end > start) start = prev_end;
    }
    if (l->count < LOG_MAX) m = &l->msg[(l->head + l->count++) % LOG_MAX];
    else { m = &l->msg[l->head]; l->head = (l->head + 1) % LOG_MAX; }

    va_list ap;
    va_start(ap, fmt);
    vsnprintf(m->text, sizeof m->text, fmt, ap);
    va_end(ap);
    m->sys = sys;
    m->cps = sys ? 140 : 42;
    m->start = start;
}

int log_typed(const LogMsg *m, double now) {
    if (now <= m->start) return 0;
    double n = (now - m->start) * m->cps;
    int len = (int)strlen(m->text);
    return n >= len ? len : (int)n;
}

int log_speaking(const Log *l, double now) {
    for (int i = l->count - 1; i >= 0 && i >= l->count - 4; i--) {
        const LogMsg *m = log_get(l, i);
        if (!m->sys && now >= m->start - 0.1 && now < msg_end(m) + 1.2) return 1;
    }
    return 0;
}
