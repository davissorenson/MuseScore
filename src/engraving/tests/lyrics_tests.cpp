/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2026 MuseScore Limited and others
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <algorithm>

#include <gtest/gtest.h>

#include "engraving/dom/chord.h"
#include "engraving/dom/factory.h"
#include "engraving/dom/lyrics.h"
#include "engraving/dom/masterscore.h"
#include "engraving/dom/measure.h"
#include "engraving/dom/note.h"
#include "engraving/dom/segment.h"
#include "engraving/dom/system.h"
#include "engraving/dom/utils.h"
#include "engraving/editing/editdata.h"
#include "engraving/editing/editlyrics.h"
#include "engraving/editing/editvisibility.h"
#include "engraving/editing/transaction/transaction.h"
#include "engraving/editing/transaction/undostack.h"
#include "utils/scorerw.h"

using namespace mu::engraving;

static const muse::io::path_t LYRICS_DATA_DIR("lyrics_data/");

class Engraving_LyricsTests : public ::testing::Test
{
};

TEST_F(Engraving_LyricsTests, PartialLyricsLineVerse)
{
    // Check partial lyrics dash verses are linked to their ending lyric
    MasterScore* score = ScoreRW::readScore(LYRICS_DATA_DIR + "partialLyricsLineVerse.mscx");

    Measure* m2 = score->first()->nextMeasure();

    ASSERT_TRUE(m2);

    ChordRest* endCR = m2->lastChordRest(0);

    ASSERT_TRUE(endCR);

    Lyrics* l1 = nullptr;
    Lyrics* l2 = nullptr;

    for (Lyrics* l : endCR->lyrics()) {
        if (l->verse() == 0) {
            l1 = l;
        }
        if (l->verse() == 1) {
            l2 = l;
        }
    }

    ASSERT_TRUE(l1);
    ASSERT_TRUE(l2);

    PartialLyricsLine* pll = findPrevPartialLyricsLineDash(l1);

    ASSERT_TRUE(pll);
    EXPECT_EQ(pll->verse(), 0);

    score->startCmd(TranslatableString::untranslatable("Lyrics tests"));
    pll->undoChangeProperty(Pid::VERSE, 1, PropertyFlags::UNSTYLED);
    score->endCmd();

    EXPECT_EQ(pll->verse(), 1);
    EXPECT_EQ(l1->verse(), 1);
    EXPECT_EQ(l2->verse(), 0);

    score->startCmd(TranslatableString::untranslatable("Lyrics tests"));
    l1->undoChangeProperty(Pid::VERSE, 0, PropertyFlags::UNSTYLED);
    score->endCmd();

    EXPECT_EQ(pll->verse(), 0);
    EXPECT_EQ(l1->verse(), 0);
    EXPECT_EQ(l2->verse(), 1);
}

// editLyrics.mscx, in quarters: m1 "a" "b" - -, m2 (start repeat) - - - -, m3 (1st volta, end repeat) - - - "c",
// m4 (2nd volta) - - - "e". All lyrics are verse 1, single, below

static Measure* measureAt(Score* score, size_t index)
{
    Measure* m = score->firstMeasure();
    for (size_t i = 0; m && i < index; ++i) {
        m = m->nextMeasure();
    }
    return m;
}

static ChordRest* chordRestAt(Score* score, size_t measureIndex, size_t index)
{
    size_t i = 0;
    for (Segment* s = measureAt(score, measureIndex)->first(SegmentType::ChordRest); s; s = s->next(SegmentType::ChordRest)) {
        if (i++ == index) {
            return toChordRest(s->element(0));
        }
    }
    return nullptr;
}

static Lyrics* lyricsAt(Score* score, size_t measureIndex, size_t index)
{
    return chordRestAt(score, measureIndex, index)->lyrics(0, PlacementV::BELOW);
}

static std::vector<PartialLyricsLine*> partialLyricsLines(Score* score)
{
    std::vector<PartialLyricsLine*> result;
    for (const auto& it : score->spanner()) {
        if (it.second->isPartialLyricsLine()) {
            result.push_back(toPartialLyricsLine(it.second));
        }
    }
    return result;
}

static Lyrics* addEmptyLyrics(Score* score, ChordRest* cr)
{
    Lyrics* lyrics = nullptr;
    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction&) {
        lyrics = Factory::createLyrics(cr);
        lyrics->setTrack(cr->track());
        score->undoAddElement(lyrics);
    });
    return lyrics;
}

// As when ending the edit of empty lyrics: returns their state, then removes them
static EditLyrics::InitialState removedEmptyLyricsState(Score* score, Lyrics* lyrics)
{
    const EditLyrics::InitialState state = EditLyrics::initialState(lyrics);
    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction&) {
        score->undoRemoveElement(lyrics);
    });
    return state;
}

// As NotationInteraction, adding new next lyrics in a separate transaction
static EditLyrics::MelismaEnds addMelisma(Score* score, const EditLyrics::InitialState& state)
{
    EditLyrics::MelismaEnds ends;
    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction& tx) {
        ends = EditLyrics::addMelisma(tx, score, state);
    });
    if (ends.isNewNextLyrics) {
        score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction&) {
            score->undoAddElement(ends.nextLyrics);
        });
    }
    return ends;
}

TEST_F(Engraving_LyricsTests, CanNavigateToNextSyllable)
{
    MasterScore* score = ScoreRW::readScore(LYRICS_DATA_DIR + "editLyrics.mscx");
    ASSERT_TRUE(score);

    EXPECT_TRUE(EditLyrics::canNavigateToNextSyllable(EditLyrics::initialState(lyricsAt(score, 0, 0))));
    // Across the end repeat
    EXPECT_TRUE(EditLyrics::canNavigateToNextSyllable(EditLyrics::initialState(lyricsAt(score, 2, 3))));
    // At the end of the score
    EXPECT_FALSE(EditLyrics::canNavigateToNextSyllable(EditLyrics::initialState(lyricsAt(score, 3, 3))));

    delete score;
}

TEST_F(Engraving_LyricsTests, NavigateToNextSyllableDashesToExistingLyrics)
{
    MasterScore* score = ScoreRW::readScore(LYRICS_DATA_DIR + "editLyrics.mscx");
    ASSERT_TRUE(score);

    Lyrics* a = lyricsAt(score, 0, 0);
    Lyrics* b = lyricsAt(score, 0, 1);
    const EditLyrics::InitialState state = EditLyrics::initialState(a);

    Lyrics* toLyrics = nullptr;
    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction& tx) {
        toLyrics = EditLyrics::navigateToNextSyllable(tx, score, state);
    });

    EXPECT_EQ(toLyrics, b);
    EXPECT_EQ(a->syllabic(), LyricsSyllabic::BEGIN);
    EXPECT_EQ(b->syllabic(), LyricsSyllabic::END);

    delete score;
}

TEST_F(Engraving_LyricsTests, NavigateToNextSyllableCreatesLyrics)
{
    MasterScore* score = ScoreRW::readScore(LYRICS_DATA_DIR + "editLyrics.mscx");
    ASSERT_TRUE(score);

    Lyrics* b = lyricsAt(score, 0, 1);
    const EditLyrics::InitialState state = EditLyrics::initialState(b);

    Lyrics* toLyrics = nullptr;
    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction& tx) {
        toLyrics = EditLyrics::navigateToNextSyllable(tx, score, state);
    });

    ASSERT_TRUE(toLyrics);
    EXPECT_EQ(toLyrics, lyricsAt(score, 0, 2));
    EXPECT_EQ(toLyrics->syllabic(), LyricsSyllabic::END);
    EXPECT_EQ(toLyrics->verse(), 0);
    EXPECT_EQ(toLyrics->textStyleType(), TextStyleType::LYRICS_ODD);
    EXPECT_EQ(b->syllabic(), LyricsSyllabic::BEGIN);

    // One undo step reverts it all
    EditData ed;
    score->undoRedo(true, &ed);
    EXPECT_FALSE(lyricsAt(score, 0, 2));
    EXPECT_EQ(b->syllabic(), LyricsSyllabic::SINGLE);

    delete score;
}

TEST_F(Engraving_LyricsTests, NavigateToNextSyllableBeforeRepeat)
{
    MasterScore* score = ScoreRW::readScore(LYRICS_DATA_DIR + "editLyrics.mscx");
    ASSERT_TRUE(score);

    // The dash from the end of the 1st volta has no end syllable
    Lyrics* c = lyricsAt(score, 2, 3);
    const EditLyrics::InitialState state = EditLyrics::initialState(c);

    Lyrics* toLyrics = nullptr;
    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction& tx) {
        toLyrics = EditLyrics::navigateToNextSyllable(tx, score, state);
    });

    EXPECT_FALSE(toLyrics);
    EXPECT_EQ(c->syllabic(), LyricsSyllabic::BEGIN);
    EXPECT_FALSE(lyricsAt(score, 3, 0));

    delete score;
}

TEST_F(Engraving_LyricsTests, NavigateToNextSyllableAfterRepeatAddsPartialDash)
{
    MasterScore* score = ScoreRW::readScore(LYRICS_DATA_DIR + "editLyrics.mscx");
    ASSERT_TRUE(score);

    // Dashing from empty lyrics at the start of the 2nd volta, which has no syllable before it to dash from
    ChordRest* initialCR = chordRestAt(score, 3, 0);
    const EditLyrics::InitialState state = removedEmptyLyricsState(score, addEmptyLyrics(score, initialCR));

    Lyrics* toLyrics = nullptr;
    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction& tx) {
        toLyrics = EditLyrics::navigateToNextSyllable(tx, score, state);
    });

    // The cursor doesn't advance
    ASSERT_TRUE(toLyrics);
    EXPECT_EQ(toLyrics->chordRest(), initialCR);
    EXPECT_EQ(toLyrics->syllabic(), LyricsSyllabic::END);

    const std::vector<PartialLyricsLine*> lines = partialLyricsLines(score);
    ASSERT_EQ(lines.size(), 1);
    EXPECT_FALSE(lines.front()->isEndMelisma());
    EXPECT_EQ(lines.front()->tick(), initialCR->tick());
    EXPECT_EQ(lines.front()->verse(), 0);

    delete score;
}

TEST_F(Engraving_LyricsTests, AddMelismaToExistingLyrics)
{
    MasterScore* score = ScoreRW::readScore(LYRICS_DATA_DIR + "editLyrics.mscx");
    ASSERT_TRUE(score);

    Lyrics* a = lyricsAt(score, 0, 0);
    Lyrics* b = lyricsAt(score, 0, 1);
    const EditLyrics::InitialState state = EditLyrics::initialState(a);

    EditLyrics::MelismaEnds ends = addMelisma(score, state);

    EXPECT_EQ(ends.nextLyrics, b);
    EXPECT_EQ(ends.fromLyrics, a);
    // A one-chord melisma
    EXPECT_EQ(a->ticks(), Lyrics::TEMP_MELISMA_TICKS);
    EXPECT_EQ(a->syllabic(), LyricsSyllabic::SINGLE);
    EXPECT_EQ(b->syllabic(), LyricsSyllabic::SINGLE);

    delete score;
}

TEST_F(Engraving_LyricsTests, AddMelismaCreatesAndExtends)
{
    MasterScore* score = ScoreRW::readScore(LYRICS_DATA_DIR + "editLyrics.mscx");
    ASSERT_TRUE(score);

    Lyrics* b = lyricsAt(score, 0, 1);

    const EditLyrics::InitialState bState = EditLyrics::initialState(b);
    EditLyrics::MelismaEnds ends = addMelisma(score, bState);

    ASSERT_TRUE(ends.nextLyrics);
    EXPECT_EQ(ends.nextLyrics, lyricsAt(score, 0, 2));
    EXPECT_EQ(ends.nextLyrics->syllabic(), LyricsSyllabic::SINGLE);
    EXPECT_EQ(ends.nextLyrics->textStyleType(), TextStyleType::LYRICS_ODD);
    EXPECT_EQ(ends.fromLyrics, b);

    // Extending again from the new lyrics, left empty, takes the melisma from b over its chord
    const EditLyrics::InitialState emptyState = removedEmptyLyricsState(score, ends.nextLyrics);
    ends = addMelisma(score, emptyState);

    ASSERT_TRUE(ends.nextLyrics);
    EXPECT_EQ(ends.nextLyrics, lyricsAt(score, 0, 3));
    EXPECT_EQ(ends.fromLyrics, b);
    EXPECT_EQ(b->ticks(), Fraction(1, 4));

    // Ending the edit of the new lyrics left empty rolls back only adding them
    EditData ed;
    score->undoRedo(true, &ed);
    EXPECT_FALSE(lyricsAt(score, 0, 3));
    EXPECT_EQ(b->ticks(), Fraction(1, 4));

    delete score;
}

TEST_F(Engraving_LyricsTests, AddMelismaBeforeRepeat)
{
    MasterScore* score = ScoreRW::readScore(LYRICS_DATA_DIR + "editLyrics.mscx");
    ASSERT_TRUE(score);

    Lyrics* c = lyricsAt(score, 2, 3);
    const EditLyrics::InitialState state = EditLyrics::initialState(c);

    EditLyrics::MelismaEnds ends = addMelisma(score, state);

    // The melisma extends past the repeat, with nothing to edit next
    EXPECT_FALSE(ends.nextLyrics);
    EXPECT_EQ(ends.fromLyrics, c);
    EXPECT_EQ(c->ticks(), Lyrics::TEMP_MELISMA_TICKS);
    EXPECT_FALSE(lyricsAt(score, 3, 0));

    delete score;
}

TEST_F(Engraving_LyricsTests, AddMelismaAfterRepeatAddsPartialMelisma)
{
    MasterScore* score = ScoreRW::readScore(LYRICS_DATA_DIR + "editLyrics.mscx");
    ASSERT_TRUE(score);

    ChordRest* initialCR = chordRestAt(score, 3, 0);
    const EditLyrics::InitialState state = removedEmptyLyricsState(score, addEmptyLyrics(score, initialCR));

    EditLyrics::MelismaEnds ends = addMelisma(score, state);

    ASSERT_TRUE(ends.nextLyrics);
    EXPECT_EQ(ends.nextLyrics, lyricsAt(score, 3, 1));
    EXPECT_FALSE(ends.fromLyrics);

    const std::vector<PartialLyricsLine*> lines = partialLyricsLines(score);
    ASSERT_EQ(lines.size(), 1);
    EXPECT_TRUE(lines.front()->isEndMelisma());
    EXPECT_EQ(lines.front()->tick(), initialCR->tick());
    EXPECT_EQ(lines.front()->ticks(), initialCR->ticks());

    delete score;
}

TEST_F(Engraving_LyricsTests, AddVerse)
{
    MasterScore* score = ScoreRW::readScore(LYRICS_DATA_DIR + "editLyrics.mscx");
    ASSERT_TRUE(score);

    Lyrics* a = lyricsAt(score, 0, 0);
    const EditLyrics::InitialState state = EditLyrics::initialState(a);

    Lyrics* added = nullptr;
    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction& tx) {
        added = EditLyrics::addVerse(tx, score, state);
    });

    ASSERT_TRUE(added);
    EXPECT_EQ(added->chordRest(), a->chordRest());
    EXPECT_EQ(added->verse(), 1);
    EXPECT_EQ(added->placement(), a->placement());
    EXPECT_EQ(added->textStyleType(), TextStyleType::LYRICS_EVEN);
    EXPECT_EQ(a->chordRest()->lyrics(1, PlacementV::BELOW), added);

    delete score;
}

// Dashes from the lyrics to the next syllable
static Lyrics* dash(Score* score, Lyrics* lyrics)
{
    const EditLyrics::InitialState state = EditLyrics::initialState(lyrics);
    Lyrics* toLyrics = nullptr;
    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction& tx) {
        toLyrics = EditLyrics::navigateToNextSyllable(tx, score, state);
    });
    return toLyrics;
}

static EditLyrics::NavigatedLyrics navigateToLyrics(Score* score, Lyrics* lyrics, bool back, bool moveOnly)
{
    const EditLyrics::InitialState state = EditLyrics::initialState(lyrics);
    EditLyrics::NavigatedLyrics navigated;
    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction& tx) {
        navigated = EditLyrics::navigateToLyrics(tx, score, state, back, moveOnly);
    });
    return navigated;
}

TEST_F(Engraving_LyricsTests, CanNavigateToLyrics)
{
    MasterScore* score = ScoreRW::readScore(LYRICS_DATA_DIR + "editLyrics.mscx");
    ASSERT_TRUE(score);

    EXPECT_TRUE(EditLyrics::canNavigateToLyrics(EditLyrics::initialState(lyricsAt(score, 0, 0)), false));
    EXPECT_TRUE(EditLyrics::canNavigateToLyrics(EditLyrics::initialState(lyricsAt(score, 0, 1)), true));
    // At the start and end of the score
    EXPECT_FALSE(EditLyrics::canNavigateToLyrics(EditLyrics::initialState(lyricsAt(score, 0, 0)), true));
    EXPECT_FALSE(EditLyrics::canNavigateToLyrics(EditLyrics::initialState(lyricsAt(score, 3, 3)), false));

    delete score;
}

TEST_F(Engraving_LyricsTests, NavigateToLyricsEndsWord)
{
    MasterScore* score = ScoreRW::readScore(LYRICS_DATA_DIR + "editLyrics.mscx");
    ASSERT_TRUE(score);

    Lyrics* a = lyricsAt(score, 0, 0);
    Lyrics* b = lyricsAt(score, 0, 1);
    ASSERT_EQ(dash(score, a), b);

    const EditLyrics::NavigatedLyrics navigated = navigateToLyrics(score, a, false, false);

    EXPECT_EQ(navigated.lyrics, b);
    EXPECT_FALSE(navigated.isNew);
    EXPECT_EQ(a->syllabic(), LyricsSyllabic::SINGLE);
    EXPECT_EQ(b->syllabic(), LyricsSyllabic::SINGLE);

    delete score;
}

TEST_F(Engraving_LyricsTests, NavigateToLyricsMoveOnly)
{
    MasterScore* score = ScoreRW::readScore(LYRICS_DATA_DIR + "editLyrics.mscx");
    ASSERT_TRUE(score);

    Lyrics* a = lyricsAt(score, 0, 0);
    Lyrics* b = lyricsAt(score, 0, 1);
    ASSERT_EQ(dash(score, a), b);

    const EditLyrics::NavigatedLyrics navigated = navigateToLyrics(score, a, false, true);

    EXPECT_EQ(navigated.lyrics, b);
    EXPECT_EQ(a->syllabic(), LyricsSyllabic::BEGIN);
    EXPECT_EQ(b->syllabic(), LyricsSyllabic::END);

    delete score;
}

TEST_F(Engraving_LyricsTests, NavigateToLyricsCreatesLyrics)
{
    MasterScore* score = ScoreRW::readScore(LYRICS_DATA_DIR + "editLyrics.mscx");
    ASSERT_TRUE(score);

    const EditLyrics::NavigatedLyrics navigated = navigateToLyrics(score, lyricsAt(score, 0, 1), false, false);

    ASSERT_TRUE(navigated.lyrics);
    EXPECT_TRUE(navigated.isNew);
    EXPECT_EQ(navigated.lyrics, lyricsAt(score, 0, 2));
    EXPECT_EQ(navigated.lyrics->syllabic(), LyricsSyllabic::SINGLE);
    EXPECT_EQ(navigated.lyrics->verse(), 0);

    delete score;
}

TEST_F(Engraving_LyricsTests, NavigateToLyricsBack)
{
    MasterScore* score = ScoreRW::readScore(LYRICS_DATA_DIR + "editLyrics.mscx");
    ASSERT_TRUE(score);

    Lyrics* a = lyricsAt(score, 0, 0);
    Lyrics* b = lyricsAt(score, 0, 1);
    ASSERT_EQ(dash(score, a), b);

    // Moving back leaves the dash
    const EditLyrics::NavigatedLyrics navigated = navigateToLyrics(score, b, true, false);

    EXPECT_EQ(navigated.lyrics, a);
    EXPECT_FALSE(navigated.isNew);
    EXPECT_EQ(a->syllabic(), LyricsSyllabic::BEGIN);
    EXPECT_EQ(b->syllabic(), LyricsSyllabic::END);

    delete score;
}

TEST_F(Engraving_LyricsTests, NavigateToVerse)
{
    MasterScore* score = ScoreRW::readScore(LYRICS_DATA_DIR + "editLyrics.mscx");
    ASSERT_TRUE(score);

    Lyrics* a = lyricsAt(score, 0, 0);
    const EditLyrics::InitialState state = EditLyrics::initialState(a);

    Lyrics* verse2 = nullptr;
    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction& tx) {
        verse2 = EditLyrics::navigateToVerse(tx, score, state, 1);
    });

    ASSERT_TRUE(verse2);
    EXPECT_EQ(verse2->chordRest(), a->chordRest());
    EXPECT_EQ(verse2->verse(), 1);
    EXPECT_EQ(verse2->placement(), a->placement());
    // The style is copied from the lyrics navigated from
    EXPECT_EQ(verse2->textStyleType(), a->textStyleType());

    // Existing lyrics of the verse aren't duplicated
    Lyrics* again = nullptr;
    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction& tx) {
        again = EditLyrics::navigateToVerse(tx, score, state, 1);
    });
    EXPECT_EQ(again, verse2);

    delete score;
}

TEST_F(Engraving_LyricsTests, ChangeLyricsVerse)
{
    MasterScore* score = ScoreRW::readScore(LYRICS_DATA_DIR + "editLyrics.mscx");
    ASSERT_TRUE(score);

    Lyrics* a = lyricsAt(score, 0, 0);
    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction& tx) {
        EditLyrics::shiftLyricsVerse(tx, a, DirectionV::DOWN);
    });
    EXPECT_EQ(a->verse(), 1);

    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction& tx) {
        EditLyrics::shiftLyricsVerse(tx, a, DirectionV::UP);
    });
    EXPECT_EQ(a->verse(), 0);

    // Not above the first verse
    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction& tx) {
        EditLyrics::shiftLyricsVerse(tx, a, DirectionV::UP);
    });
    EXPECT_EQ(a->verse(), 0);

    delete score;
}

TEST_F(Engraving_LyricsTests, AddLyrics)
{
    // Tests the function which adds lyrics during midi import
    MasterScore* score = ScoreRW::readScore(LYRICS_DATA_DIR + "editLyrics.mscx");
    ASSERT_TRUE(score);

    ChordRest* cr = chordRestAt(score, 0, 2);
    EditLyrics::addLyrics(score, cr->tick(), 0, u"la");
    ASSERT_TRUE(cr->lyrics(0, PlacementV::BELOW));
    EXPECT_EQ(cr->lyrics(0, PlacementV::BELOW)->xmlText(), u"la");

    // Blank text adds nothing
    ChordRest* cr2 = chordRestAt(score, 0, 3);
    EditLyrics::addLyrics(score, cr2->tick(), 0, u"  ");
    EXPECT_TRUE(cr2->lyrics().empty());

    delete score;
}

// verseNumbers.mscx: 12 measures of quarters, each with lyrics. m1-m8 have 2 verses, on several systems, then after
// a line break m9-m12 have verse 1 only. The first syllable of verse 2 starts with a quote

static void setStyle(Score* score, Sid sid, const PropertyValue& value)
{
    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction&) {
        score->undoChangeStyleVal(sid, value);
    });
}

static MasterScore* readVerseNumbersScore(bool showVerseNumbers = true)
{
    MasterScore* score = ScoreRW::readScore(LYRICS_DATA_DIR + "verseNumbers.mscx");
    if (score && showVerseNumbers) {
        setStyle(score, Sid::lyricsShowVerseNumbers, true);
    }
    return score;
}

// The numbers in each measure, as "<measure>/<chord>:<text>", sorted
static std::vector<std::string> verseNumbers(Score* score)
{
    std::vector<std::string> result;
    size_t measureIndex = 0;
    for (Measure* m = score->firstMeasure(); m; m = m->nextMeasure(), ++measureIndex) {
        size_t index = 0;
        for (Segment* s = m->first(SegmentType::ChordRest); s; s = s->next(SegmentType::ChordRest), ++index) {
            for (const Lyrics* lyrics : toChordRest(s->element(0))->lyrics()) {
                if (const LyricsVerseNumber* number = lyrics->verseNumber()) {
                    result.push_back(std::to_string(measureIndex) + "/" + std::to_string(index) + ":"
                                     + number->plainText().toStdString());
                }
            }
        }
    }
    std::sort(result.begin(), result.end());
    return result;
}

static std::vector<std::string> expectedVerseNumbers(Score* score)
{
    std::vector<std::string> result;
    size_t measureIndex = 0;
    for (Measure* m = score->firstMeasure(); m; m = m->nextMeasure(), ++measureIndex) {
        if (m->isFirstInSystem()) {
            result.push_back(std::to_string(measureIndex) + "/0:1.");
            if (measureIndex < 8) {
                result.push_back(std::to_string(measureIndex) + "/0:2.");
            }
        }
    }
    return result;
}

static Lyrics* verseAt(Score* score, size_t measureIndex, size_t index, int verse)
{
    return chordRestAt(score, measureIndex, index)->lyrics(verse, PlacementV::BELOW);
}

static size_t secondSystemStart(Score* score)
{
    size_t index = 1;
    while (!measureAt(score, index)->isFirstInSystem()) {
        ++index;
    }
    return index;
}

TEST_F(Engraving_LyricsTests, VerseNumbersAreOffByDefault)
{
    MasterScore* score = readVerseNumbersScore(false);
    ASSERT_TRUE(score);

    EXPECT_TRUE(verseNumbers(score).empty());

    delete score;
}

TEST_F(Engraving_LyricsTests, VerseNumbersAtStartOfSystems)
{
    MasterScore* score = readVerseNumbersScore();
    ASSERT_TRUE(score);

    // At least two systems with both verses, and one with verse 1 only
    ASSERT_LT(secondSystemStart(score), 8);
    ASSERT_TRUE(measureAt(score, 8)->isFirstInSystem());
    EXPECT_EQ(verseNumbers(score), expectedVerseNumbers(score));

    setStyle(score, Sid::lyricsShowVerseNumbers, false);
    EXPECT_TRUE(verseNumbers(score).empty());

    EditData ed;
    score->undoRedo(true, &ed);
    EXPECT_EQ(verseNumbers(score), expectedVerseNumbers(score));

    delete score;
}

TEST_F(Engraving_LyricsTests, VerseNumbersFollowLineBreaks)
{
    MasterScore* score = readVerseNumbersScore();
    ASSERT_TRUE(score);
    const std::vector<std::string> before = verseNumbers(score);

    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction&) {
        measureAt(score, 0)->undoSetBreak(true, LayoutBreakType::LINE);
    });
    ASSERT_TRUE(measureAt(score, 1)->isFirstInSystem());
    EXPECT_NE(verseNumbers(score), before);
    EXPECT_EQ(verseNumbers(score), expectedVerseNumbers(score));

    EditData ed;
    score->undoRedo(true, &ed);
    EXPECT_EQ(verseNumbers(score), before);

    delete score;
}

TEST_F(Engraving_LyricsTests, VerseNumbersRemainAfterPartialLayout)
{
    MasterScore* score = readVerseNumbersScore();
    ASSERT_TRUE(score);
    const std::vector<std::string> before = verseNumbers(score);

    // This only lays out the first system. The first measure of the second one is tried at the end of it, then restored
    const size_t second = secondSystemStart(score);
    const Lyrics* lyrics = verseAt(score, second, 0, 1);
    ASSERT_TRUE(lyrics->verseNumber());
    const PointF pos = lyrics->verseNumber()->pagePos();

    score->doLayoutRange(measureAt(score, 0)->tick(), measureAt(score, 0)->tick());

    ASSERT_EQ(secondSystemStart(score), second);
    EXPECT_EQ(verseNumbers(score), before);
    ASSERT_TRUE(lyrics->verseNumber());
    EXPECT_NEAR(lyrics->verseNumber()->pagePos().x(), pos.x(), 1e-6);
    EXPECT_NEAR(lyrics->verseNumber()->pagePos().y(), pos.y(), 1e-6);

    delete score;
}

TEST_F(Engraving_LyricsTests, VerseNumbersPosition)
{
    MasterScore* score = readVerseNumbersScore(false);
    ASSERT_TRUE(score);

    const Lyrics* first = verseAt(score, 0, 0, 0);
    const Lyrics* second = verseAt(score, 0, 0, 1);
    const double xFirst = first->ldata()->pos().x();
    const double xSecond = second->ldata()->pos().x();

    setStyle(score, Sid::lyricsShowVerseNumbers, true);
    ASSERT_TRUE(first->verseNumber());
    ASSERT_TRUE(second->verseNumber());

    // The lyrics keep their position relative to the note
    EXPECT_DOUBLE_EQ(first->ldata()->pos().x(), xFirst);
    EXPECT_DOUBLE_EQ(second->ldata()->pos().x(), xSecond);

    auto left = [](const TextBase* text) { return text->pageX() + text->ldata()->bbox().left(); };
    auto right = [](const TextBase* text) { return text->pageX() + text->ldata()->bbox().right(); };
    auto baseline = [](const TextBase* text) { return text->pagePos().y() + text->ldata()->blocks.front().y(); };

    // Both numbers are left of the wider verse 2, including its quote, by the distance from the style
    ASSERT_LT(left(second), left(first));
    const double pad = score->style().styleAbsolute(Sid::lyricsVerseNumberPad);
    EXPECT_NEAR(left(second) - right(second->verseNumber()), pad, 1e-6);
    EXPECT_NEAR(right(first->verseNumber()), right(second->verseNumber()), 1e-6);
    EXPECT_NEAR(baseline(first->verseNumber()), baseline(first), 1e-6);
    EXPECT_NEAR(baseline(second->verseNumber()), baseline(second), 1e-6);

    setStyle(score, Sid::lyricsVerseNumberPad, Spatium(2.0));
    EXPECT_NEAR(left(second) - right(second->verseNumber()), score->style().styleAbsolute(Sid::lyricsVerseNumberPad), 1e-6);
    EXPECT_GT(score->style().styleAbsolute(Sid::lyricsVerseNumberPad), pad);

    delete score;
}

TEST_F(Engraving_LyricsTests, VerseNumbersStayRightOfSystemStart)
{
    MasterScore* score = readVerseNumbersScore();
    ASSERT_TRUE(score);

    // With this distance, the numbers don't fit below the clef unless space is made for them
    setStyle(score, Sid::lyricsVerseNumberPad, Spatium(10.0));
    const size_t second = secondSystemStart(score);
    const Lyrics* lyrics = verseAt(score, second, 0, 0);
    ASSERT_TRUE(lyrics->verseNumber());
    const System* system = measureAt(score, second)->system();
    const double left = lyrics->verseNumber()->pageX() + lyrics->verseNumber()->ldata()->bbox().left();
    EXPECT_GE(left, system->pageX() + system->leftMargin() - 1e-6);

    delete score;
}

TEST_F(Engraving_LyricsTests, VerseNumbersOnFirstSyllable)
{
    MasterScore* score = readVerseNumbersScore();
    ASSERT_TRUE(score);

    // Verse 1 starts on the second note, verse 2 becomes verse 10
    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction&) {
        score->undoRemoveElement(verseAt(score, 0, 0, 0));
        verseAt(score, 0, 0, 1)->undoChangeProperty(Pid::VERSE, 9);
    });

    ASSERT_TRUE(verseAt(score, 0, 1, 0)->verseNumber());
    EXPECT_EQ(verseAt(score, 0, 1, 0)->verseNumber()->plainText(), u"1.");
    ASSERT_TRUE(verseAt(score, 0, 0, 9)->verseNumber());
    EXPECT_EQ(verseAt(score, 0, 0, 9)->verseNumber()->plainText(), u"10.");

    EditData ed;
    score->undoRedo(true, &ed);
    EXPECT_EQ(verseNumbers(score), expectedVerseNumbers(score));

    delete score;
}

TEST_F(Engraving_LyricsTests, VerseNumbersBeforeDash)
{
    MasterScore* score = readVerseNumbersScore();
    ASSERT_TRUE(score);

    // Split a word of each verse between the first two systems
    const size_t second = secondSystemStart(score);
    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction&) {
        for (int verse : { 0, 1 }) {
            verseAt(score, second - 1, 3, verse)->undoChangeProperty(Pid::SYLLABIC, int(LyricsSyllabic::BEGIN));
            verseAt(score, second, 0, verse)->undoChangeProperty(Pid::SYLLABIC, int(LyricsSyllabic::END));
        }
    });
    ASSERT_EQ(secondSystemStart(score), second);

    const MStyle& style = score->style();
    for (LyricsDashSystemStart dashStart : { LyricsDashSystemStart::STANDARD, LyricsDashSystemStart::UNDER_HEADER,
                                             LyricsDashSystemStart::UNDER_FIRST_NOTE }) {
        setStyle(score, Sid::lyricsDashPosAtStartOfSystem, int(dashStart));
        for (int verse : { 0, 1 }) {
            const Lyrics* lyrics = verseAt(score, second, 0, verse);
            const LyricsVerseNumber* number = lyrics->verseNumber();
            ASSERT_TRUE(number);
            const LyricsLine* line = verseAt(score, second - 1, 3, verse)->separator();
            ASSERT_TRUE(line);
            ASSERT_EQ(line->spannerSegments().size(), 2);
            const LyricsLineSegment* segment = toLyricsLineSegment(line->spannerSegments().back());
            ASSERT_EQ(segment->ldata()->dashes().size(), 1);

            const LineF& dash = segment->ldata()->dashes().front();
            EXPECT_GE(segment->pageX() + dash.x1(),
                      number->pageX() + number->ldata()->bbox().right() + style.styleAbsolute(Sid::lyricsVerseNumberPad) - 1e-6);
            EXPECT_LE(segment->pageX() + dash.x2(), lyrics->pageX() + lyrics->ldata()->bbox().left() + 1e-6);
            EXPECT_GE(dash.x2() - dash.x1(), style.styleAbsolute(Sid::lyricsDashMinLength) - 1e-6);
        }
    }

    delete score;
}

TEST_F(Engraving_LyricsTests, HideVerseNumber)
{
    MasterScore* score = readVerseNumbersScore();
    ASSERT_TRUE(score);

    const Lyrics* first = verseAt(score, 0, 0, 0);
    const Lyrics* second = verseAt(score, 0, 0, 1);
    ASSERT_TRUE(first->verseNumber());

    // Hide and show a number which is selected together with a note
    Note* note = toChord(chordRestAt(score, 0, 1))->upNote();
    auto select = [&]() {
        score->select(first->verseNumber());
        score->select(note, SelectType::ADD);
    };

    auto expectSelected = [&]() {
        EXPECT_EQ(score->selection().elements().size(), 2);
        EXPECT_TRUE(muse::contains(score->selection().elements(), static_cast<EngravingItem*>(first->verseNumber())));
        EXPECT_TRUE(first->verseNumber()->selected());
        EXPECT_TRUE(note->selected());
    };

    auto edit = [&](void (*func)(Transaction&, Score*)) {
        score->setSelectionChanged(false);
        score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction& tx) {
            func(tx, score);
        });
        ASSERT_TRUE(first->verseNumber());
        ASSERT_TRUE(second->verseNumber());
        // The number was created again, and selected again
        expectSelected();
        EXPECT_TRUE(score->selectionChanged());
    };

    auto expectVisible = [&](bool visible) {
        EXPECT_EQ(first->verseNumber()->visible(), visible);
        EXPECT_EQ(first->verseNumberVisible(), visible);
        EXPECT_TRUE(first->visible());
        EXPECT_TRUE(second->verseNumber()->visible());
    };

    select();
    expectSelected();
    edit(EditVisibility::toggleVisible);
    expectVisible(false);

    EditData ed;
    score->undoRedo(true, &ed);
    expectVisible(true);
    score->undoRedo(false, &ed);
    expectVisible(false);

    select();

    edit(EditVisibility::toggleVisible);
    expectVisible(true);
    edit(EditVisibility::setSelectedElementsInvisible);
    expectVisible(false);
    edit(EditVisibility::setSelectedElementsVisible);
    expectVisible(true);

    // The number of an invisible syllable is invisible
    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction&) {
        verseAt(score, 0, 0, 0)->undoChangeProperty(Pid::VISIBLE, false);
    });
    EXPECT_FALSE(first->verseNumber()->visible());
    EXPECT_TRUE(first->verseNumberVisible());

    // A number which is not added again is deselected
    setStyle(score, Sid::lyricsShowVerseNumbers, false);
    ASSERT_FALSE(first->verseNumber());
    EXPECT_EQ(score->selection().elements(), std::vector<EngravingItem*>({ note }));

    delete score;
}

TEST_F(Engraving_LyricsTests, HiddenVerseNumberTakesNoSpace)
{
    MasterScore* score = readVerseNumbersScore(false);
    ASSERT_TRUE(score);

    // A long distance, so that visible numbers move the first note of the system
    setStyle(score, Sid::lyricsVerseNumberPad, Spatium(10.0));
    const ChordRest* cr = chordRestAt(score, 8, 0);
    const double x = cr->pageX();

    setStyle(score, Sid::lyricsShowVerseNumbers, true);
    LyricsVerseNumber* number = verseAt(score, 8, 0, 0)->verseNumber();
    ASSERT_TRUE(number);
    EXPECT_GT(cr->pageX(), x + 1.0);

    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction&) {
        number->undoChangeProperty(Pid::VISIBLE, false);
    });
    EXPECT_NEAR(cr->pageX(), x, 1e-6);

    delete score;
}

TEST_F(Engraving_LyricsTests, SaveHiddenVerseNumber)
{
    MasterScore* score = readVerseNumbersScore();
    ASSERT_TRUE(score);

    Lyrics* lyrics = verseAt(score, 0, 0, 0);
    EXPECT_FALSE(String::fromUtf8(ScoreRW::writeElement(lyrics)).contains(u"verseNumberVisible"));

    lyrics->setVerseNumberVisible(false);
    EXPECT_TRUE(String::fromUtf8(ScoreRW::writeElement(lyrics)).contains(u"<verseNumberVisible>0</verseNumberVisible>"));

    Lyrics* read = toLyrics(ScoreRW::writeReadElement(lyrics));
    ASSERT_TRUE(read);
    EXPECT_FALSE(read->verseNumberVisible());
    delete read;

    Lyrics* copy = lyrics->clone();
    EXPECT_FALSE(copy->verseNumberVisible());
    delete copy;

    delete score;
}

TEST_F(Engraving_LyricsTests, OnlyVisibilityOfVerseNumbersCanBeChanged)
{
    MasterScore* score = readVerseNumbersScore();
    ASSERT_TRUE(score);

    LyricsVerseNumber* number = verseAt(score, 0, 0, 0)->verseNumber();
    ASSERT_TRUE(number);
    EXPECT_TRUE(number->getProperty(Pid::VISIBLE).isValid());

    for (Pid pid : { Pid::COLOR, Pid::OFFSET, Pid::Z, Pid::AUTOPLACE, Pid::FONT_SIZE }) {
        EXPECT_FALSE(number->getProperty(pid).isValid());
    }

    const size_t index = score->undoStack()->currentIndex();
    score->transactionManager()->transaction(TranslatableString::untranslatable("Engraving lyrics tests"), [&](Transaction&) {
        number->undoChangeProperty(Pid::OFFSET, PointF(1.0, 1.0));
        number->reset();
    });
    EXPECT_EQ(score->undoStack()->currentIndex(), index);
    EXPECT_TRUE(number->offset().isNull());

    delete score;
}

TEST_F(Engraving_LyricsTests, VerseNumbersInContinuousView)
{
    MasterScore* score = readVerseNumbersScore();
    ASSERT_TRUE(score);

    score->setLayoutMode(LayoutMode::LINE);
    score->doLayout();
    EXPECT_EQ(verseNumbers(score), std::vector<std::string>({ "0/0:1.", "0/0:2." }));

    score->doLayoutRange(measureAt(score, 5)->tick(), measureAt(score, 5)->tick());
    EXPECT_EQ(verseNumbers(score), std::vector<std::string>({ "0/0:1.", "0/0:2." }));

    score->setLayoutMode(LayoutMode::PAGE);
    score->doLayout();
    EXPECT_EQ(verseNumbers(score), expectedVerseNumbers(score));

    delete score;
}

TEST_F(Engraving_LyricsTests, VerseNumbersAreNotSaved)
{
    MasterScore* score = readVerseNumbersScore();
    ASSERT_TRUE(score);
    ASSERT_FALSE(verseNumbers(score).empty());

    const Lyrics* lyrics = verseAt(score, 0, 0, 0);
    ASSERT_TRUE(lyrics->verseNumber());
    const String xml = String::fromUtf8(ScoreRW::writeElement(lyrics));
    EXPECT_TRUE(xml.contains(u"<text>Sun</text>"));
    EXPECT_FALSE(xml.contains(u"1.<"));
    EXPECT_FALSE(xml.contains(u"VerseNumber"));

    // A copy has no number until it is laid out
    Lyrics* copy = lyrics->clone();
    EXPECT_FALSE(copy->verseNumber());
    delete copy;

    delete score;
}
