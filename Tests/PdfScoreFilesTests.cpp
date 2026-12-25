#include <juce_core/juce_core.h>
#include "../Source/Model/Session.h"

// タブ譜のファイルを選んだとき (Session::setScoreFiles): PDF をいくつか選んだら、名前の順で 1 つ目を今のタブ、2 つ目からを新しいタブに
class PdfScoreFilesTests final : public juce::UnitTest
{
public:
    PdfScoreFilesTests() : juce::UnitTest ("PdfScoreFiles", "Model") {}

    void runTest() override
    {
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tabs");
        const auto a = dir.getChildFile ("song-02.pdf"), b = dir.getChildFile ("song-10.pdf"), gp = dir.getChildFile ("tab.gp");

        beginTest ("Several PDFs: name order, the first in the current tab, the rest in new tabs");
        {
            Session s;
            expectEquals (s.setScoreFiles ({ b, a }), 1);   // 選んだ順が逆でも、名前の順 (02 → 10)
            expectEquals ((int) s.tabs.size(), 2);
            expectEquals (s.activeTab, 0);
            expectEquals (s.scorePath(), a.getFullPathName());
            expectEquals (s.tabs[1].path, b.getFullPathName());
            s.activeTab = 1;
            expectEquals (s.scorePath(), b.getFullPathName());
        }

        beginTest ("One PDF, or a PDF with a .gp, uses only the first file");
        {
            Session s;
            expectEquals (s.setScoreFiles ({ a }), 0);
            expectEquals (s.scorePath(), a.getFullPathName());
            expectEquals ((int) s.tabs.size(), 1);

            expectEquals (s.setScoreFiles ({ gp, a }), 0);
            expectEquals (s.scorePath(), a.getFullPathName());   // 名前の順で song-02.pdf が先 (tab.gp は PDF でないので使わない)
            expectEquals ((int) s.tabs.size(), 1);
        }

        beginTest ("No more than 5 tabs");
        {
            Session s;
            juce::Array<juce::File> many;
            for (int i = 0; i < 8; ++i)
                many.add (dir.getChildFile ("p" + juce::String (i) + ".pdf"));
            expectEquals (s.setScoreFiles (many), Session::maxTabs - 1);
            expectEquals ((int) s.tabs.size(), Session::maxTabs);
            expectEquals (s.addTab(), -1);
        }

        beginTest ("The tabs are saved and read back");
        {
            Session s;
            s.setScoreFiles ({ a, b });
            s.activeTab = 1;
            const auto loaded = Session::fromVar (s.toVar());
            expectEquals ((int) loaded.tabs.size(), 2);
            expectEquals (loaded.tabs[1].path, b.getFullPathName());
            expectEquals (loaded.activeTab, 1);
        }

        beginTest ("PDF repeats: overlaps replaced, sorted, saved per tab");
        {
            Session s;
            s.setScoreFiles ({ a, b });
            auto& lead = s.tabs[0].pdfRepeats;
            expect (Session::addPdfRepeat (lead, { 1.5, 2.2, 3 }));
            expect (Session::addPdfRepeat (lead, { 0.2, 0.8, 2 }));
            expect (! Session::addPdfRepeat (lead, { 0.9, 0.9, 2 }));   // 始め = 終わりは置かない
            expectEquals ((int) lead.size(), 2);
            expectEquals (lead[0].start, 0.2);                           // 始めの順
            expect (Session::addPdfRepeat (lead, { 2.0, 2.5, 99 }));    // 1.5〜2.2 と重なる → 置き換え。回数は 8 まで
            expectEquals ((int) lead.size(), 2);
            expectEquals (lead[1].start, 2.0);
            expectEquals (lead[1].count, Session::maxPdfRepeatCount);

            Session::addPdfRepeat (s.tabs[1].pdfRepeats, { 0.1, 0.4, 4 });

            const auto loaded = Session::fromVar (s.toVar());
            expectEquals ((int) loaded.tabs[0].pdfRepeats.size(), 2);
            expectEquals (loaded.tabs[0].pdfRepeats[1].end, 2.5);
            expectEquals ((int) loaded.tabs[1].pdfRepeats.size(), 1);
            expectEquals (loaded.tabs[1].pdfRepeats[0].count, 4);

            s.activeTab = 0;
            s.setScoreFiles ({ a });                                      // 別の PDF を選んだら、そのタブの分は消える
            expect (s.tabs[0].pdfRepeats.empty());
            expectEquals ((int) s.tabs[1].pdfRepeats.size(), 1);
        }

        beginTest ("An older file with a lead and a backing PDF becomes two tabs");
        {
            auto* score = new juce::DynamicObject();
            score->setProperty ("path", a.getFullPathName());
            score->setProperty ("pdf_backing_path", b.getFullPathName());
            juce::Array<juce::var> repeats;   // [[0.1, 0.4, 3]] (波かっこで入れ子にすると、コピーになって平らになる)
            repeats.add (juce::var (juce::Array<juce::var> { 0.1, 0.4, 3 }));
            score->setProperty ("pdf_backing_repeats", repeats);
            score->setProperty ("active", "backing");
            score->setProperty ("backing_name", "Rhythm");
            auto* root = new juce::DynamicObject();
            root->setProperty ("score", juce::var (score));
            const auto old = Session::fromVar (juce::var (root));
            expectEquals ((int) old.tabs.size(), 2);
            expectEquals (old.tabs[0].path, a.getFullPathName());
            expectEquals (old.tabs[1].path, b.getFullPathName());
            expectEquals (old.tabs[1].name, juce::String ("Rhythm"));
            expectEquals ((int) old.tabs[1].pdfRepeats.size(), 1);
            expectEquals (old.activeTab, 1);
        }

        beginTest ("PDF speed: saved in %, and an older 'bars per screen' is read as the same speed");
        {
            Session s;
            s.pdfSpeedPercent = 150;
            expectEquals (Session::fromVar (s.toVar()).pdfSpeedPercent, 150);

            // 前の版の保存: 1画面 24 小節 = 100% (12 小節) の半分の速さ → 50%
            auto old = s.toVar();
            if (auto* score = old["score"].getDynamicObject())
            {
                score->removeProperty ("pdf_speed_percent");
                score->setProperty ("pdf_bars_per_screen", 24);
            }
            expectEquals (Session::fromVar (old).pdfSpeedPercent, 50);

            // どちらも無い (PDF の前のセッション) → 100%
            if (auto* score = old["score"].getDynamicObject())
                score->removeProperty ("pdf_bars_per_screen");
            expectEquals (Session::fromVar (old).pdfSpeedPercent, 100);
        }
    }
};

static PdfScoreFilesTests pdfScoreFilesTests;
