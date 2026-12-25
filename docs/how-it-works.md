# How Lacuna works

Lacuna runs a very small language model on your computer and lets you interfere with one part of it at a time, while it is
speaking. This is how that is done, what was measured, and what didn't work.

[36 and 36](#36-and-36) · [The engine](#the-engine) · [What a held key does](#what-a-held-key-does) ·
[Why not just switch it off?](#why-not-just-switch-it-off) · [The word underneath](#the-word-underneath) ·
[Letting go](#letting-go) · [The pull](#the-pull) · [Who said that?](#who-said-that) · [Sound](#sound) ·
[Speed and memory](#speed-and-memory) · [What I threw away](#what-i-threw-away) · [How it was tested](#how-it-was-tested) ·
[What isn't known](#what-isnt-known) · [What came before](#what-came-before)

## 36 and 36

The storyteller is `stories15M`, a model with about 15 million parameters that Andrej Karpathy trained on children's stories. It has six layers,
and each layer has six attention heads. An attention head is a small part that looks back over the words so far and decides
which of them matter to the next one. Six times six is 36. Ten digits and 26 letters is also 36.

That coincidence is the whole idea. Nothing has to be grouped, scrolled or hidden: every head has a key, and every key is a head.

The keys are read in columns, `1 Q A Z`, `2 W S X`, and so on. The first six belong to the first layer and the last six to the
last, so thought runs roughly from your left hand to your right. Keys are matched by position, so this holds on any layout.

## The engine

[`src/engine.cpp`](../src/engine.cpp) is a plain Llama-style model in C++, with no machine learning library. It reads Karpathy's `llama2.c`
file format in 32-bit floats and works through one token at a time. A token is a word or part of one.

For each token and each layer:

1. The model's current state is normalised and turned into a query, a key and a value for each head.
2. Each head compares its query with the keys of every earlier token and mixes their values accordingly.
3. The six heads' results are put side by side, projected back, and added to the state.
4. A small feed-forward network adds its own contribution.

After six layers, the state becomes a score for each of the 32,000 tokens in the vocabulary. The earlier keys and values are kept in a cache, so each new
token costs one pass and not a re-reading of the whole story.

## What a held key does

It changes one number, between steps 2 and 3. Each head's result is multiplied by a gain before it joins the others:

```cpp
z[h] = gain[h] * out[h];   // 1 leaves the head alone, 0 silences it
```

With no key held, every gain is 1. A held key sets its own head's gain below zero. The head still looks at the same words and
reaches the same result. The result then arrives backwards, and usually several times louder. Several keys at once simply set several gains.

Later heads read what earlier ones wrote, so a push in the first layer reaches everything after it, and a push in the last
layer only reaches the final choice.

## Why not just switch it off?

That was the plan, and it failed. Switching a head off is the usual experiment, and the usual finding is that models cope well.
So did this one: the story changed, but it still read like a story. You could hold a key and not know that you had done
anything.

To put numbers on that, [`tools/probe.cpp`](../tools/probe.cpp) tells a story for 40 tokens, holds one key for the next 24, and
lets go. An untouched mind reads the same words alongside with the same random numbers, so the two can be compared token by
token. It counts how soon they first disagree, how many of the 24 tokens differ, and how many are **clearly wrong**, which means the
untouched mind gave that token less than one chance in a thousand.

| Gain | Stories for each head | Changed within 6 tokens | Tokens changed while held | Clearly wrong |
|---|---|---|---|---|
| 0, switched off | 12 | 45% | 8.7% | 0.2% |
| -1 | 12 | 71% | 20.7% | 3.9% |
| -2 | 16 | 83% | 33.4% | 9.2% |
| -3 | 12 | 90% | 44.5% | 16.4% |
| -4 | 16 | 95% | 54.8% | 24.2% |
| -5 | 16 | 97% | 62.8% | 32.1% |
| -6 | 12 | 98% | 69.2% | 40.4% |
| -8 | 16 | 100% | 77.7% | 51.7% |
| 4, louder but not reversed | 12 | 73% | 23.1% | 3.8% |

Every row is an average over all 36 heads, and the averages hide a lot. At a gain of -2, one head already ruins 87% of its
tokens, while the gentlest makes 0.3% clearly wrong. No single gain suits every key.

So each key has its own: the gentlest push tried that made about one token in five clearly wrong, or -8 where nothing gentler was enough. They run from -1 to -8, and they
are in [`src/keymap.hpp`](../src/keymap.hpp). Then the finished set was measured over 200 stories for each key:

| Lacuna's own gains | Average | Range over the 36 keys |
|---|---|---|
| Changed within 6 tokens | 96.9% | 90% to 100% |
| Tokens changed while held | 59.5% | |
| Clearly wrong | 26.0% | 11.6% to 72.9% |

The stories used for choosing the gains are among those 200, so this is a description of the set and not an independent test of it. The
strongest key is `W`, the head that was already ruinous at -2. Its gain is only -1, and it still makes 72.9% of tokens clearly wrong.

## The word underneath

When a word goes wrong, the small word beneath it is what the storyteller would have said. Finding it honestly takes two things.

**A second mind.** While a key is held, Lacuna runs the model twice for every token: once with your push and once without. Both read the same
story, including the words already bent. So the small word answers "what would it have said *here*, given everything on the
page?" It is not a line from some other, undamaged story.

**The same dice.** A language model doesn't have one next word. It has odds, and a random draw picks among them. If the two minds drew separately,
they would often differ by luck alone. So the draw uses noise tied to the story's seed, the position and the token itself:

```cpp
score[token] = log(chance[token]) + gumbel(seed, position, token);   // the highest score is said
```

This is called the Gumbel-max trick. It picks each token exactly as often as its odds say it should, and two minds with the same odds
always pick the same one. With no key held, the two never differed in any measured story. When they do differ, your key is the reason.

The odds are sharpened a little first (a temperature of 0.8), and only the likeliest tokens that together hold 90% of the chance can be chosen.

One more step: models speak in tokens, and half a word under a word looks like a mistake. So when the untouched mind wanted only the start
of a word, it is allowed to go on until the word is finished.

## Letting go

A model's memory is its cache, and a pushed mind fills that cache with pushed readings. In the 200-story run, where the damaged memory was kept,
10.5% of tokens were still changing more than eight tokens after the key came up. It felt like a fault.

So at release the pushed mind is thrown away. The untouched one has been reading the same words all along, and it carries on. The
odd words stay on the page, and it has to make what it can of them. That is why recoveries are often funny: a perfectly
healthy mind is trying to be polite about "Mrinkudeth".

The next hold begins with a fresh copy of the healthy mind.

## The pull

A gentle key can go a couple of seconds without changing a word, which used to look like a broken key. But the odds have moved, even when the
word hasn't. Lacuna measures how far, as half the sum of the differences between the two minds' chances for every token. This
is the total variation distance: 0 means they agree entirely, and 1 means they share nothing.

It sets three things: the weight of the line under a word that stood, the line at the foot of the key, and how flat the note goes.

## Who said that?

Pause and choose a word, and the keys that mattered to it rise. This asks a different question, and does use the ordinary
experiment. Lacuna goes back to that moment and thinks it again 36 times, each with one head switched off, and
sees how much less likely the word becomes. For a word in several pieces, it adds up the first four.

It is a rough answer. Heads cover for each other, so two that share a job can both look unimportant when switched off one at a time. If nothing stands
out, Lacuna says so.

## Sound

Each head is a sine wave in one wide, open chord, lower towards the first layer and higher towards the last. A held key's voice comes forward, the
rest step back, and its pitch falls by 1.2% plus up to 7.5% more with the pull. At its flattest, that is about a semitone and a half.

I recorded the app through a private output with no speakers, during a retelling of a known story, and compared the pitch heard with the pitch intended.
Over 23.6 seconds and three held keys the correlation was 0.997, with a mean error of 0.20 percentage points.

## Speed and memory

Two passes for every token run at 166 tokens a second on one processor thread of the computer Lacuna was made on. The story is told at about four, which is reading pace, so the
engine is asleep most of the time. There is no graphics card involved. The sums are written so that the compiler can use wide vector instructions where the
processor has them.

Memory stayed level at about 178 MB through a five-minute run. While paused, Lacuna used no measurable processor time over ten seconds.

The model lives on its own thread. The window only ever receives finished snapshots of the story, so the keys never wait for it.

## What I threw away

**Key Notes.** This was meant to be the reason to come back: a notebook that learns each key's habits, so that you could name the keys. I set the bar beforehand.
After ten evenings of play, most keys had to show habits a person would recognise.

- In ten simulated evenings, 120 stories and about 27 holds of each key, **9 of 36 keys** showed a habit, and 2 of those showed two.
- Checked against 288 new stories, only **5 of the 11 habits** held up.
- The habits are real, just slow. With 80 holds, `K` showed eight, among them "next", "soon" and "every". Getting every key that far would take about fifty evenings.

A notebook that is empty or wrong for weeks is no reason to come back, so it went. Its test program went with it, but its
[output](measurements/key-notes-10-evenings.txt) is here.

**Steering.** Could you play the keys to bring a story round to a chosen word? Finding the word seemed to come mostly from luck. Only
[three stories were finished](measurements/aiming-3-stories.txt), so this is weak evidence, and somebody could fairly try again.

**A name for each key.** It would be lovely if one key were "names" and another "endings". In [160 stories](measurements/key-voices-160-stories.txt), a simple guesser
could tell which key had been held from the words of one hold 21.6% of the time, against 2.8% by chance. So the keys do differ. But no
key has a job you could write on it.

## How it was tested

- **The engine against a second one.** The tests hold a separate, slower version in double precision, with no cache, and check that both give the same answers on small made-up models, touched and untouched.
- **Files that lie.** Damaged models, vocabularies and saved takes must be refused with a readable reason, and never crash.
- **The real app, driven by a script.** [`tools/uiplay`](../tools/uiplay) starts it in a hidden desktop session and presses keys. Every screen was then looked at, in six window sizes, light and dark.
- **Rough handling.** Keys hammered at random, all 36 held at once, the sound server taken away mid-story, broken files.
- **Memory checks.** The same runs, on a build that watches for memory errors and undefined behaviour.

This was repeated in full rounds until one of them found nothing. That was the tenth.

## What isn't known

- **How it feels to people.** It has been measured much more than it has been played.
- **Whether the best gains are the best to play.** "One token in five clearly wrong" is a guess at the sweet spot between unnoticeable and noise.
- **Whether any of this carries over to larger models.** This one is tiny, and knows one kind of story.
- **What each head is for.** Turning a head backwards shows that it matters, not what it does.

## What came before

Interfering with heads is old and well studied.

- [Are Sixteen Heads Really Better than One?](https://arxiv.org/abs/1905.10650) (Michel, Levy and Neubig, 2019) found that many heads can be removed with little harm.
- [Analyzing Multi-Head Self-Attention](https://arxiv.org/abs/1905.09418) (Voita and others, 2019) found that a few specialised heads do most of the work.
- [TinyStories](https://arxiv.org/abs/2305.07759) (Eldan and Li, 2023) showed that very small models can tell stories that hold together, which is what makes this possible on one thread.
- [llama2.c](https://github.com/karpathy/llama2.c) (Karpathy) is where the storyteller and its file format come from.

The closest tools I found are these:

- [Rewire](https://github.com/carloslfu/rewire) changes heads and layers of a much larger model in the browser, and compares the original answer with the changed one.
- [attention-explorer](https://github.com/gabrielmpr/attention-explorer) lets you switch any of 16 heads off and then have the model write.
- [Neshter](https://discuss.huggingface.co/t/i-made-a-local-tool-to-poke-at-attention-heads-in-small-llms-and-test-cutting-them/192378) measures and cuts heads in small models, locally.

They are for studying a model. I found no equivalent of playing one, with a head under every key, held and let go in the middle of a sentence. That
isn't proof that there is none.
