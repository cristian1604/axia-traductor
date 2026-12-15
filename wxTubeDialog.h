#ifndef WXTUBEDIALOG_H
#define WXTUBEDIALOG_H
#include <wx/dialog.h>
#include <wx/textctrl.h>
#include "CncPath.h"
#include "TurnStock.h"

/**
	Diálogo "Medidas del tubo": diámetros exterior e interior del tubo en bruto
	para la simulación del desbaste, cuando el encabezado del programa no los
	trae. Propone los que se están usando y dice de dónde salen. Los valores son
	solo para el dibujo: no se escriben en el programa.
**/
class wxTubeDialog : public wxDialog {
private:
	wxTextCtrl *m_outer;
	wxTextCtrl *m_inner;
	CncStock result;

	void OnAccept(wxCommandEvent &event);
	void OnAutomatic(wxCommandEvent &event);
public:
	// `manual`: los valores en uso los cargó el usuario (permite volver a los del programa)
	wxTubeDialog(wxWindow *parent, const StockDefinition &current, bool manual);
	// Tras aceptar: el tubo cargado, o uno no válido para volver a los datos del programa
	const CncStock &GetTube() const { return result; }
};

#endif
