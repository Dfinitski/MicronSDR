/*
 * This file is part of MicronSDR, a modified version of ExpertSDR
 *
 * MicronSDR is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3, or (at your option)
 * any later version.
 *
 * MicronSDR is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with GNU Radio; see the file COPYING.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street,
 * Boston, MA 02110-1301, USA.
 *
 *
 * Copyright (C) 2012 Valery Mikhaylovsky
 * The authors can be reached by email at maksimus1210@gmail.com
 */

#include <QtGlobal>
#include <QSet>

#include "WdgMem.h"

WdgMem::WdgMem(int *MainFreq, QButtonGroup *pMode, QWidget *parent) : QWidget(parent)
{
	ui.setupUi(this);
	pAddStation = new WdgAddStation;
	pIqReader = new WavReader;

	pMainFreq = MainFreq;
	pModeButtons = pMode;
	connect(pAddStation, SIGNAL(Station(QString, int, int)), this, SLOT(addNewStation(QString, int, int)));
	m_pEditorFocusAction = new QAction(tr("Set focus to editor"), this);
	m_pEditorFocusAction->setShortcut(Qt::Key_Return);
	m_pEditorFocusAction->setShortcutContext(Qt::WidgetShortcut);
	connect(m_pEditorFocusAction, SIGNAL(triggered()), this, SLOT(OnThisMemory()));
	ui.leComment->addAction(m_pEditorFocusAction);
	ui.twMem->setSelectionBehavior(QAbstractItemView::SelectRows);
	// v365 / v369: Comment takes all the room left (the stretch is its own); Freq (v366: was
	// Frequency, its values MHz.kHz without the Hz) and Mode as wide as their titles, wider only
	// for a longer value (fitColumns: measured - ResizeToContents left them much wider, with the
	// room of the sort arrow); the Mode values and title centred
	ui.twMem->horizontalHeader()->setStretchLastSection(false);

    ui.twMem->horizontalHeader()->setSectionsMovable(true);
    ui.twMem->horizontalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    ui.twMem->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    ui.twMem->horizontalHeader()->setSortIndicatorShown(false);	// v369: no arrow over a tight title
    for(int c = 0; c < 3; c++)                      // v371: all titles centred, as their values
        if(QTableWidgetItem *h = ui.twMem->horizontalHeaderItem(c))
            h->setTextAlignment(Qt::AlignCenter);
    fitColumns();

    ui.twMem->horizontalHeader()->setMinimumHeight(20);
	ui.widget_11->hide();				// v353: no Comment field and M button (Add sets the frequency and mode)
	connect(ui.pbMemory, SIGNAL(clicked()), this, SLOT(OnThisMemory()));
	connect(ui.twMem, SIGNAL(cellDoubleClicked (int, int)), this, SLOT(OnTwDoubleClick(int, int)));
	connect(ui.pbDel, SIGNAL(clicked()), this, SLOT(OnDelStation()));
	connect(ui.pbAdd, SIGNAL(clicked()), this, SLOT(OnAddMemory()));
	pIqList = new fileList(ui.tabWidget->widget(1));
	connect(pIqList, SIGNAL(isStart(bool)), this, SIGNAL(isStart(bool)));
	connect(pIqList, SIGNAL(isChangedPlayFile(bool)), this, SIGNAL(isChangedPlayFile(bool)));
	iqPlayed = false;
    pIqList->resize(ui.tabWidget->widget(0)->size());
}

WdgMem::~WdgMem()
{
	delete pIqList;
	delete pIqReader;
}

// The IQ list fills its own tab page (the page may be taken out of the tab widget: the IQ
// Recorder tab is removed for now - then widget(1) does not exist)
void WdgMem::resizeEvent(QResizeEvent *event)
{
	ui.tabWidget->resize(event->size());
	if(pIqList->parentWidget())
		pIqList->resize(pIqList->parentWidget()->size());
}

void WdgMem::showEvent(QShowEvent *event)
{
    Q_UNUSED(event);
    fitColumns();                       // v369: the fonts of the style sheets are known now
    if(pIqList->parentWidget())
        pIqList->resize(pIqList->parentWidget()->size());
}

void WdgMem::writeSettings(QSettings *pS)
{
	pS->beginGroup("WdgMem");
        pS->setValue("IqRecorderLastPath", lastPath);
        pIqList->writeSettings(pS);
        pS->setValue("memCtationCount", memList.count());
        for(int i = 0; i < memList.count(); i++)
        {
        	pS->setValue("memStationName" + QString::number(i), memList.at(i).Comment);
        	pS->setValue("memStationMode" + QString::number(i), memList.at(i).Mode);
        	pS->setValue("memStationFreq" + QString::number(i), memList.at(i).Freq);
        }
	pS->endGroup();
}

void WdgMem::readSettings(QSettings *pS)
{
	Clear();
	pS->beginGroup("WdgMem");
		lastPath = pS->value("IqRecorderLastPath", "C:/").toString();
        pIqList->readSettings(pS);
        int tmpCnt = pS->value("memCtationCount", 0).toInt();
        if(tmpCnt > 0)
        {
        	MEM_ITEM tmpItem;
        	for(int i = 0; i < tmpCnt; i++)
        	{
        		tmpItem.Comment = pS->value("memStationName" + QString::number(i), "").toString();
        		tmpItem.Mode = pS->value("memStationMode" + QString::number(i), "").toInt();
        		tmpItem.Freq = pS->value("memStationFreq" + QString::number(i), "").toInt();
        		addNewStation(tmpItem.Comment, tmpItem.Freq, tmpItem.Mode);
        	}
        }

	pS->endGroup();
}

void WdgMem::OnTwDoubleClick(int Row, int Column)
{
	bool Ok;
	QString Str;
	int Mode;
	// v366: the frequency in Hz kept in the item (its text has no Hz); a text of the old form
	// (MHz.kHz.Hz) read as before
	int Freq = 0;
	const QVariant hz = ui.twMem->item(Row, 1)->data(Qt::UserRole);
	if(hz.isValid())
	{
		Freq = hz.toInt();
		Ok = Freq > 0;
	}
	else
	{
		Str = ui.twMem->item(Row, 1)->text();
		Str.remove(QChar('.'), Qt::CaseInsensitive);
		Freq = Str.toInt(&Ok);
	}
	if(Ok)
	{
		if(ui.twMem->item(Row, 2)->text() == "LSB")
			Mode = LSB;
		else if(ui.twMem->item(Row, 2)->text() == "USB")
			Mode = USB;
		else if(ui.twMem->item(Row, 2)->text() == "DSB")
			Mode = DSB;
		else if(ui.twMem->item(Row, 2)->text() == "AM")
			Mode = AM;
		else if(ui.twMem->item(Row, 2)->text() == "SAM")
			Mode = SAM;
		else if(ui.twMem->item(Row, 2)->text() == "FMN")
			Mode = FMN;
		else if(ui.twMem->item(Row, 2)->text() == "CWL")
			Mode = CWL;
		else if(ui.twMem->item(Row, 2)->text() == "CWU")
			Mode = CWU;
		else if(ui.twMem->item(Row, 2)->text() == "FDV" || ui.twMem->item(Row, 2)->text() == "SPEC")
			Mode = FDV;
		else if(ui.twMem->item(Row, 2)->text() == "DIGL")
			Mode = DIGL;
		else if(ui.twMem->item(Row, 2)->text() == "DIGU")
			Mode = DIGU;
		else
			Mode = DRM;
		emit FreqMem(Freq, Mode);
	}
}

// v369: Freq and Mode as wide as their titles, wider only as far as their longest value needs;
// Comment (stretched) has the rest
void WdgMem::fitColumns()
{
	QHeaderView *h = ui.twMem->horizontalHeader();
	const QFontMetrics hf(h->font()), cf(ui.twMem->font());
	const int pad = 14;									// the margins of a title (4 + 4 + its line) and of a cell
	for(int c = 1; c <= 2; c++)
	{
		int w = 0;
		if(QTableWidgetItem *t = ui.twMem->horizontalHeaderItem(c))
			w = hf.horizontalAdvance(t->text());
		for(int r = 0; r < ui.twMem->rowCount(); r++)
			if(QTableWidgetItem *it = ui.twMem->item(r, c))
				w = qMax(w, cf.horizontalAdvance(it->text()));
		h->resizeSection(c, w + pad);
	}
}

void WdgMem::addNewStation(QString Comment, int Freq, int Mode)
{
	QTableWidgetItem *pTwiComment = new QTableWidgetItem;
	QTableWidgetItem *pTwiFreq = new QTableWidgetItem;
	QTableWidgetItem *pTwiMode = new QTableWidgetItem;
	int i = ui.twMem->rowCount();
	MEM_ITEM item;
	// v353 / v354: no comment - a number: the smallest one no numbered station has (a deleted
	// station's number is given again; those with a comment of their own are not counted)
	if(Comment.trimmed().isEmpty())
	{
		QSet<int> used;
		for(const MEM_ITEM &m : memList)
		{
			bool ok = false;
			const int n = m.Comment.trimmed().toInt(&ok);
			if(ok && n > 0)
				used.insert(n);
		}
		int n = 1;
		while(used.contains(n))
			n++;
		Comment = QString::number(n);
	}
	item.Comment = Comment;
	item.Freq = Freq;
	item.Mode = Mode;
	memList.append(item);
	// v369: not sorted while the row is filled (a sorted table moved the row after its first cell:
	// the next cells went into another row)
	const bool sorted = ui.twMem->isSortingEnabled();
	ui.twMem->setSortingEnabled(false);
    if(Comment != "")
	{
		ui.twMem->insertRow(i);
        pTwiComment->setText(Comment);
		pTwiComment->setTextAlignment(Qt::AlignCenter);		// v371: centred, as Freq and Mode
		ui.twMem->setItem(i, 0, pTwiComment);
		pTwiFreq->setText(QString::number(Freq/1000000.0, 'f', 3));	// v366: MHz.kHz, no Hz
		pTwiFreq->setTextAlignment(Qt::AlignCenter);			// v371
		pTwiFreq->setData(Qt::UserRole, Freq);					// v366: the Hz for the recall
		ui.twMem->setItem(i, 1, pTwiFreq);

		switch(Mode)
		{
			case LSB:
				pTwiMode->setText("LSB");
			break;
			case USB:
				pTwiMode->setText("USB");
			break;
			case DSB:
				pTwiMode->setText("DSB");
			break;
			case AM:
				pTwiMode->setText("AM");
			break;
			case SAM:
				pTwiMode->setText("SAM");
			break;
			case FMN:
				pTwiMode->setText("FMN");
			break;
			case CWL:
				pTwiMode->setText("CWL");
			break;
			case CWU:
				pTwiMode->setText("CWU");
			break;
			case FDV:
				pTwiMode->setText("FDV");
			break;
			case DIGL:
				pTwiMode->setText("DIGL");
			break;
			case DIGU:
				pTwiMode->setText("DIGU");
			break;
			default:
				pTwiMode->setText("DRM");
			break;
		}
		pTwiMode->setTextAlignment(Qt::AlignCenter);		// v365
		ui.twMem->setItem(i, 2, pTwiMode);
        }
	ui.twMem->setSortingEnabled(sorted);
	fitColumns();
}

void WdgMem::addNewStation(QString Comment, QString Freq, QString Mode)
{
	QTableWidgetItem *pTwiComment = new QTableWidgetItem;
	QTableWidgetItem *pTwiFreq = new QTableWidgetItem;
	QTableWidgetItem *pTwiMode = new QTableWidgetItem;
	int i = ui.twMem->rowCount();
	const bool sorted = ui.twMem->isSortingEnabled();		// v369: as above
	ui.twMem->setSortingEnabled(false);
	if(Comment != "")
	{
		ui.twMem->insertRow(i);
		pTwiComment->setText(Comment);
		pTwiFreq->setText(Freq);
		pTwiMode->setText(Mode);
		pTwiComment->setTextAlignment(Qt::AlignCenter);		// v371
		pTwiFreq->setTextAlignment(Qt::AlignCenter);
		pTwiMode->setTextAlignment(Qt::AlignCenter);		// v365
		ui.twMem->setItem(i, 0, pTwiComment);
		ui.twMem->setItem(i, 1, pTwiFreq);
		ui.twMem->setItem(i, 2, pTwiMode);
	}
	ui.twMem->setSortingEnabled(sorted);
	fitColumns();
}

void WdgMem::OnAddMemory()
{
	pAddStation->prepare(*pMainFreq, pModeButtons->checkedId());	// v353: the frequency and mode now
	pAddStation->show();
	pAddStation->activateWindow();
}

void WdgMem::OnDelStation()
{
	int i = ui.twMem->currentRow();
	if(ui.twMem->currentRow() < 0)
			return;
	// v369: its memory found by its values (the rows are in another order once sorted)
	const QString com = ui.twMem->item(i, 0) ? ui.twMem->item(i, 0)->text() : QString();
	const int hz = ui.twMem->item(i, 1) ? ui.twMem->item(i, 1)->data(Qt::UserRole).toInt() : 0;
	int at = -1;
	for(int k = 0; k < memList.size() && at < 0; k++)
		if(memList.at(k).Comment == com && (hz <= 0 || memList.at(k).Freq == hz))
			at = k;
	ui.twMem->removeRow(i);
	ui.twMem->setCurrentCell(i, 1);
	if(at >= 0)
		memList.removeAt(at);
	fitColumns();
}

void WdgMem::OnThisMemory()
{
	QString Str = ui.leComment->text();
	addNewStation(Str , *pMainFreq, pModeButtons->checkedId());
}

void WdgMem::SetAllocateRow(int index)
{
	int size = ui.twMem->rowCount();

	if(ui.twMem->rowCount() == 0)
		return;
	if(index >= ui.twMem->rowCount())
		index = ui.twMem->rowCount()-1;
	else if(index < 0)
		index = 0;

	ui.twMem->selectRow(index);
	OnTwDoubleClick(index, 0);
}

int WdgMem::SelectedRowIndex()
{
	return ui.twMem->currentRow();
}

void WdgMem::Clear()
{
	pIqList->Clear();
}

void WdgMem::OnAddIqFile()
{
	QStringList files = QFileDialog::getOpenFileNames(this, tr("Open IQ Wav file"), lastPath, tr("IQ Wav files (*.wav *.wave )"));
	QFileInfo info;
	QTableWidgetItem *pTwiEna;
	QTableWidgetItem *pTwiName;
	QTableWidgetItem *pTwiTime;
	for(quint32 i = 0; i < static_cast<quint32>(files.count()); i++)
	{
		info.setFile(files.at(i));
		if(info.isFile())
		{
			lastPath = info.filePath();
			FileInfo fInfo;
			fInfo.path = info.absoluteFilePath();
			fInfo.name = info.fileName();
			fInfo.time = QTime(0, 0, 10, 0);
			filesList << fInfo;
            pTwiEna  = new QTableWidgetItem;
			pTwiName = new QTableWidgetItem;
			pTwiTime = new QTableWidgetItem;
			pTwiName->setText(info.baseName());
		}
	}
}

void WdgMem::readIqBuf(void *pInL, void *pInR, quint32 FrameCount)
{
	pIqList->readBuf(pInL, pInR, FrameCount);
}

bool WdgMem::isWavPlay()
{
	return pIqList->isPlay();
}

int WdgMem::sampleRateIndex()
{
	if((pIqList->sampleRate() == 48000) || (pIqList->sampleRate() == 96000) || (pIqList->sampleRate() == 192000))
        return (pIqList->sampleRate()/48000-1);
	return -1;
}

int WdgMem::sampleRate()
{
	return (pIqList->sampleRate());
}

quint32 WdgMem::centralFreq()
{
	return pIqList->centralFrequency();
}

void WdgMem::setCentralFreq(int freq)
{
	pIqList->setCentralFreq(freq);
}

int WdgMem::getCentralFreq()
{
	return pIqList->centralFrequency();
}

bool WdgMem::isPlay()
{
	return pIqList->isPlay();
}

void WdgMem::Stop()
{
	pIqList->stop();
}
















