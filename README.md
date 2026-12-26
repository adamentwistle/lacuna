<p align="center">
  <img src="assets/readme/banner.svg" width="100%" alt="Lacuna. Hold a key and the story goes sideways. Let go and it recovers.">
</p>

<p align="center">
  <a href="docs/how-it-works.md"><b>How it works, in depth</b></a>
  &nbsp;·&nbsp; <a href="#get-started">Get started</a>
  &nbsp;·&nbsp; <a href="#keys-worth-holding-first">Keys to try</a>
  &nbsp;·&nbsp; <a href="#the-honest-limits">Limits</a>
  &nbsp;·&nbsp; <a href="#contributing-and-licence">Contributing</a>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Linux-Wayland-14211F?style=flat-square" alt="Linux, Wayland">
  <img src="https://img.shields.io/badge/C%2B%2B20-GTK_4-14211F?style=flat-square" alt="C++20 and GTK 4">
  <img src="https://img.shields.io/badge/runs-on_your_computer-14211F?style=flat-square" alt="Runs on your computer">
  <img src="https://img.shields.io/badge/status-experimental-B80F3C?style=flat-square" alt="Experimental">
</p>

<p align="center">
  <img src="assets/readme/hero.gif" width="100%" alt="A story appears: Once upon a time, there was a little girl named Lily. She loved to play outside in the garden. The E key goes down and the words turn crimson: She knew that day to to to to to to to toy. Under each one, in small type, is the word the storyteller would have said. The key comes up and the story carries on: box. She would pick out her favorite toys and bring them inside to play with.">
</p>
<p align="center"><sub>The real app at real speed, with E held for three seconds. A test script pressed the key, and I picked this run from six.</sub></p>

## You only notice a mind when it slips

A language model writes so smoothly that it is easy to forget anything is doing the writing. The words arrive, they make
sense, and there is nothing to see.

So here is a very small one, telling a children's story on your own computer. It has 36 working parts, called attention heads.
Your keyboard has 36 letters and digits. **Hold a key, and that part of its mind pulls the wrong way until you let go.**

The sentence bends while you watch. Under each word that went wrong, in small type, is the word it would have said if you had
left it alone. Then you let go, and it does its best to make sense of what it just heard itself say.

## Keys worth holding first

| Hold | What it did in one real run |
|---|---|
| **E** | "She loved to play outside in the garden. *She knew* that *day to to to to to to to toy* box. She would pick out her favorite toys" |
| **W** | "dolls and *her* favorite *doll, Mrinkudeth, Mraa age.* One day, Lily's mommy told her they were going to the park" |
| **T** | "One day, *Tim was very excited and the other day* he was going to play with his friends." |
| **F** | "*Lily wanted* to play *in* the *house and Lily said,* “Max, come here! Let's go inside and have some fun!”" |
| **J** | A gentle one. Most words stand, but you can see it pulling at them |

The altered words are in italics. You won't get these same lines, because every story is new. Hold two keys at once if you like. Hold
all 36 and there is not much story left.

## You can see what you are doing to it

<table>
  <tr>
    <td width="33%" align="center"><img src="assets/readme/pull.gif" width="250" alt="J is held. Nine words in a row stay the same but are underlined in crimson, then two change: was walking, where the storyteller wanted saw and playing."></td>
    <td width="33%" align="center"><img src="assets/readme/ask.gif" width="250" alt="The story is paused. As each word is chosen with the arrow keys, different keys on the keyboard rise and darken."></td>
    <td width="33%" align="center"><img src="assets/readme/dark.gif" width="250" alt="The same app in dark colours. W is held, and the story says: her favorite favorite story every time she went to bed."></td>
  </tr>
  <tr>
    <td valign="top"><b>Even a gentle key shows</b><br>A line under a word means a key was pulling and the word stood. The heavier the line, the harder the pull.</td>
    <td valign="top"><b>Ask who said that</b><br>Pause and choose any word. The keys that mattered most to it rise.</td>
    <td valign="top"><b>At home in the dark</b><br>It follows your desktop, or you can choose light or dark yourself.</td>
  </tr>
</table>
<p align="center"><sub>All three are real runs at real speed.</sub></p>

- **It has a voice.** Every key is one note in a very quiet chord. A held key drags its note flat, as far as it is dragging the story.
- **Take it back.** Ctrl+Z undoes your last hold, and Ctrl+R tells the same story again with your holds in it.
- **Begin it yourself.** Ctrl+L lets you write the opening line.
- **Keep a good one.** Ctrl+S saves a take as a small text file, and Ctrl+O plays it back.
- **No need to hold.** With Ctrl+K, a key stays down until you press it again.
- **Your layout.** Keys work by where they are, and show the letters you have.

<p align="center">
  <img src="assets/readme/screens.png" width="100%" alt="Four screens: the keys that mattered to a word, the menu, writing the opening line, and the keyboard shortcuts">
</p>

## Get started

There is no package yet, so you build it. You need **Linux with Wayland**, a C++20 compiler, CMake 3.25, **GTK 4.20 or newer**,
PipeWire, GoogleTest and pkg-config. On Arch Linux:

```sh
sudo pacman -S --needed base-devel cmake gtk4 libpipewire gtest pkgconf
```

1. Get the code.

   ```sh
   git clone https://github.com/adamentwistle/lacuna
   cd lacuna
   ```

2. Get the storyteller. It is too large for this repository, so a short script downloads its two files, 61 MB in all, and checks them. [Read it first](scripts/get-model.sh) if you like.

   ```sh
   ./scripts/get-model.sh
   ```

3. Build it, test it and open it.

   ```sh
   cmake -B build -DCMAKE_INSTALL_PREFIX="$PWD/install"
   cmake --build build -j
   ctest --test-dir build
   cmake --install build
   ./install/bin/lacuna
   ```

The story starts by itself. Hold a letter.

> [!TIP]
> To have Lacuna in your app launcher, use `-DCMAKE_INSTALL_PREFIX="$HOME/.local"` in step 3 instead.

| Key | What it does |
|---|---|
| **A to Z, 0 to 9** | Hold to pull the story the wrong way |
| **Space** | Pause or go on |
| **Return** | New story |
| **Arrow keys**, or click a word | Choose a word and see which keys mattered to it |
| **F1**, **F10** | All the shortcuts, the menu |

## How it works

```mermaid
flowchart TD
    A["The story so far"] --> B["The mind, left alone"]
    A --> C["The mind, with your<br>key held down"]
    B -- "same roll of the dice" --> D["The word it would<br>have said"]
    C -- "same roll of the dice" --> E["The word it says"]
    D -- "small, underneath" --> F["The page"]
    E -- "large" --> F
```

While a key is down, two copies of the model read the same story. One is left alone. In the other, the head under your key has
its output turned round and made stronger before it joins the rest. Both choose their next word with the same random numbers, so
when the words differ, your key is the reason.

When you let go, the story keeps the damage, but the mind doesn't. It carries on with a healthy memory of some very odd sentences.

**[The full write-up](docs/how-it-works.md)** covers the engine, why simply switching a head off wasn't enough, how the word
underneath is found, and what I tried and threw away.

<details>
<summary><b>The measurements</b></summary>
<br>

A token is a word or part of one. "Clearly wrong" means the untouched mind gave that token less than one chance in a thousand.

| What a held key does | Story changed within 6 tokens | Tokens changed while held | Clearly wrong |
|---|---|---|---|
| Switches its head off (12 stories for each head) | 45% | 8.7% | 0.2% |
| Lacuna's own push for each key (200 stories for each key) | 97% | 59.5% | 26% |

These are averages over all 36 heads. By key, Lacuna's push changed 90% to 100% of stories within six tokens, and made 12% to 73%
of tokens clearly wrong.

| | |
|---|---|
| **Speed** | 166 tokens a second on one processor thread of the computer it was made on, running both minds. The story needs about four |
| **Memory** | Level at about 178 MB through a five-minute run |
| **Sound** | The recorded bend matched the intended one to within 0.2 percentage points on average, in one 24-second take |

The raw output is in [docs/measurements](docs/measurements).

</details>

<details>
<summary><b>Finding your way around the code</b></summary>
<br>

| File | What it does |
|---|---|
| `src/engine.cpp` | Runs the model, chooses tokens, turns them into text |
| `src/teller.cpp` | The two minds: what was said, what was meant, who mattered, saving and replaying |
| `src/keymap.hpp` | Which key is which head, and how hard each one pushes |
| `src/app/voice.cpp` | Keeps the storytelling on its own thread, at reading pace |
| `src/app/page.cpp`, `keys.cpp` | Draw the story and the keyboard |
| `src/app/sound.cpp` | The chord |
| `src/app/main.cpp` | The window, menu, shortcuts and files |
| `tools/probe.cpp`, `voices.cpp`, `aim.cpp` | The experiments behind the numbers |
| `tools/uiplay` | Drives the app in a hidden session, with a pretend keyboard |

[docs/design.md](docs/design.md) explains why it looks the way it does.

</details>

<details>
<summary><b>Something not working?</b></summary>
<br>

- **"The storyteller is missing":** the two model files are not where Lacuna looks. The screen names the folder. Run `./scripts/get-model.sh`, then build and install again.
- **CMake can't find GTK 4.20:** your distribution's version is too old. GTK 4.20 came out in September 2025.
- **No sound:** there is none until you hold a key. Then check that PipeWire is running, and that Sound is ticked in the menu.
- **Only a few keys work at once:** many keyboards can't report more than a few letters together. Ctrl+K lets you press them one after another.

</details>

## The honest limits

- **It is a toy for understanding, and you may be done with it after an evening.** I tried two ideas to give it a longer life, and removed both because they failed their own tests.
- **It only knows small children's stories, in English.** It can be silly without any help, and some altered words aren't words at all.
- **A key is not "grammar" or "names".** Keys do have habits, but faint ones that take dozens of holds to show.
- **The push is stronger than an ordinary experiment.** Researchers usually switch a head off. That was too subtle to feel, so Lacuna turns it backwards.
- **A story ends after about a minute.** The model can only remember 256 tokens.
- **It has mostly been tested by scripts**, in a hidden sway session with pretend keys. The only real desktop it has been opened on is Hyprland. Nobody has yet properly tried it with real speakers, a real keyboard with many keys down, a spoken screen reader, the desktop's own file dialog, or a computer going to sleep.

Everything happens on your computer. There is no network code in the app, and the only thing it saves by itself is your settings,
in `~/.config/lacuna`.

## Contributing and licence

Bug reports, ideas and pull requests are welcome. [CONTRIBUTING.md](CONTRIBUTING.md) explains how.

The app is free to use, including at work. The code is here to read and improve, but **not to reuse in other projects or
redistribute**. The [licence](LICENSE) has the full terms.

The story model is not in this repository. [Its page](https://huggingface.co/karpathy/tinyllamas) says MIT, and says it was trained
on the TinyStories dataset, but **names no licence for those stories**. Bear that in mind before you pass the model on. The notices for
the model and its vocabulary are in [licenses](licenses).

## Thanks

[Andrej Karpathy](https://github.com/karpathy/llama2.c) trained the storyteller and wrote llama2.c, whose file format Lacuna reads.
Ronen Eldan and Yuanzhi Li showed with [TinyStories](https://arxiv.org/abs/2305.07759) that a model this small can tell a story at
all. The type is Noto Serif and Noto Serif Display ([SIL Open Font License](data/fonts/OFL.txt)).

<p align="center"><br><img src="assets/icon.svg" width="56" alt=""><br><sub>Thirty-six keys. Be gentle.</sub></p>
